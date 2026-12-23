/* ---------------------------------------------------------------------------
 * rtos.cpp — OpenPane kernel: task table, scheduler, context switch, tick.
 *
 * Read in this order:
 *   1. task_create()       — fills a TCB and plants the fake stack frame
 *   2. scheduler_start()   — creates idle, sets priorities, issues SVC #0
 *   3. SVC_Handler         — first launch into task 0
 *   4. SysTick_Handler     — 1 ms tick: wake sleepers, request a switch
 *   5. PendSV_Handler      — the context switch itself
 *   6. pendsv_switch()     — the C half of PendSV: save, check, pick
 *
 * docs/phase1-rtos.md walks through all of this with diagrams.
 * ------------------------------------------------------------------------- */

#include "rtos.hpp"
#include "critical.hpp"
#include "task_frame.hpp"
#include "stm32f4xx.h"
#include <stdio.h>

/* ---- Kernel state --------------------------------------------------------*/

static TCB      tasks[MAX_TASKS];
static uint8_t  num_tasks          = 0;
static uint8_t  idle_index         = 0;
static uint8_t  current_task_index = 0;

static volatile uint32_t global_ms_tick = 0;
static volatile uint32_t idle_count     = 0;

alignas(8) static uint32_t idle_stack[IDLE_STACK_WORDS];

/* Where a task lands if its function returns. Tasks are supposed to loop
 * forever; returning is a bug, so make it loud instead of jumping into
 * garbage (which is what happened with LR = 0xFFFFFFFD in the old frame). */
static void task_exit_trap(void)
{
    kernel_panic("task returned", tasks[current_task_index].name);
}

static void idle_task(void *)
{
    while (true) {
        idle_count++;
        /* Wait For Interrupt: stop the core clock until the next interrupt
         * (at worst the next SysTick). This is where the CPU "rests" when
         * every other task is blocked. Later: enter Stop mode instead. */
        __WFI();
    }
}

/* ---- Task management -----------------------------------------------------*/

int task_create(const char *name, TaskFunc func, void *arg,
                uint32_t *stack, uint32_t stack_words)
{
    /* Room for the 17-word initial frame plus a canary plus a bit of real
     * work. Anything smaller is certainly a mistake. */
    if (num_tasks >= MAX_TASKS || stack_words < 64)
        return -1;

    /* Fill the whole stack with a known pattern (for the high-water mark)
     * and put the canary at the very bottom. */
    for (uint32_t i = 0; i < stack_words; ++i)
        stack[i] = STACK_FILL;
    stack[0] = STACK_CANARY;

    TCB &t        = tasks[num_tasks];
    t.task_func   = func;
    t.arg         = arg;
    t.name        = name;
    t.stack_base  = stack;
    t.stack_words = stack_words;
    t.has_deadline = false;
    t.timed_out    = false;
    t.wake_tick    = 0;
    t.stack_pointer = task_stack_init(stack + stack_words,
                                      reinterpret_cast<uint32_t>(func),
                                      reinterpret_cast<uint32_t>(arg),
                                      reinterpret_cast<uint32_t>(&task_exit_trap));
    t.state = TaskState::READY;

    return num_tasks++;
}

void scheduler_start(void)
{
    /* Idle goes last so application tasks keep the indices they were
     * created with. */
    idle_index = static_cast<uint8_t>(task_create("idle", idle_task, nullptr,
                                                  idle_stack, IDLE_STACK_WORDS));

    /* PendSV and SysTick both at the lowest priority:
     *  - PendSV must never interrupt another handler mid-way; it should run
     *    only once every other ISR has finished (tail-chaining).
     *  - SysTick at the same level means the two never preempt each other,
     *    so neither sees the other's half-updated state. */
    NVIC_SetPriority(PendSV_IRQn,  KERNEL_LOWEST_PRIORITY);
    NVIC_SetPriority(SysTick_IRQn, KERNEL_LOWEST_PRIORITY);
    /* SVC is used once, from thread mode, before anything else is running. */
    NVIC_SetPriority(SVCall_IRQn, 0);

    /* SysTick is started inside the SVC handler (svc_first_task_sp), not
     * here: a tick arriving between here and the SVC would pend PendSV while
     * no task context exists yet, and PendSV would "save" registers through
     * an uninitialised PSP. */

    current_task_index = 0;
    tasks[0].state     = TaskState::RUNNING;

    /* SVC #0 → SVC_Handler, which "returns" into task 0. */
    __asm volatile("SVC #0");

    /* Unreachable: the SVC handler never comes back here. */
    while (true) {}
}

void task_delay(uint32_t ms)
{
    if (ms == 0) {
        task_yield();
        return;
    }
    {
        CriticalSection cs;
        kernel_block_current(ms);
    }
    /* PendSV fires as soon as the CriticalSection is left and switches us
     * out. Execution continues here after SysTick sets us READY again and
     * the scheduler picks us. */
    kernel_yield();
}

void task_yield(void) { kernel_yield(); }

uint32_t kernel_ticks(void) { return global_ms_tick; }

/* ---- Introspection -------------------------------------------------------*/

uint8_t     task_count(void)              { return num_tasks; }
const char *task_name(uint8_t i)          { return i < num_tasks ? tasks[i].name : "?"; }
TaskState   task_state(uint8_t i)         { return i < num_tasks ? tasks[i].state : TaskState::UNUSED; }
uint32_t    kernel_idle_count(void)       { return idle_count; }

uint32_t task_stack_unused_words(uint8_t i)
{
    if (i >= num_tasks)
        return 0;
    /* Walk up from just above the canary until the fill pattern stops. */
    uint32_t n = 0;
    for (uint32_t w = 1; w < tasks[i].stack_words && tasks[i].stack_base[w] == STACK_FILL; ++w)
        ++n;
    return n;
}

/* ---- Kernel internals (sync.cpp) -----------------------------------------*/

uint8_t kernel_current(void) { return current_task_index; }

void kernel_block_current(uint32_t timeout_ms)
{
    TCB &t       = tasks[current_task_index];
    t.timed_out  = false;
    t.has_deadline = (timeout_ms != WAIT_FOREVER);
    if (t.has_deadline)
        t.wake_tick = global_ms_tick + timeout_ms;
    t.state = TaskState::BLOCKED;
}

void kernel_wake(uint8_t index)
{
    TCB &t = tasks[index];
    t.has_deadline = false;
    t.timed_out    = false;   /* woken by a real event, not by the clock */
    if (t.state == TaskState::BLOCKED)
        t.state = TaskState::READY;
}

bool kernel_current_timed_out(void) { return tasks[current_task_index].timed_out; }

void kernel_yield(void)
{
    /* Setting PENDSVSET asks the NVIC to run PendSV as soon as nothing of
     * higher priority is active (and BASEPRI allows it). The DSB makes sure
     * all earlier writes — e.g. our state = BLOCKED — are complete first; the
     * ISB makes the pend take effect before the next instruction. */
    SCB->ICSR = SCB_ICSR_PENDSVSET_Msk;
    __DSB();
    __ISB();
}

/* ---- Context switch: C half ----------------------------------------------
 * Called from PendSV_Handler with the outgoing task's stack pointer (after
 * its software frame was pushed). Returns the incoming task's stack pointer.
 * Runs in Handler mode on the MSP. */
extern "C" uint32_t pendsv_switch(uint32_t old_sp)
{
    CriticalSection cs;   /* kernel-aware ISRs may change task states */

    TCB &out = tasks[current_task_index];
    out.stack_pointer = reinterpret_cast<volatile uint32_t *>(old_sp);

    /* Cheap overflow detection: if the lowest stack word is no longer the
     * canary, the task wrote past the end of its stack. Whatever is below it
     * in RAM (another task's stack, globals) is probably corrupted already,
     * so stop right here with a useful message. */
    if (out.stack_base[0] != STACK_CANARY)
        kernel_panic("stack overflow", out.name);

    if (out.state == TaskState::RUNNING)
        out.state = TaskState::READY;

    TaskState states[MAX_TASKS];
    for (uint8_t i = 0; i < num_tasks; ++i)
        states[i] = tasks[i].state;

    current_task_index = pick_next_task(states, num_tasks, current_task_index, idle_index);
    tasks[current_task_index].state = TaskState::RUNNING;

    return reinterpret_cast<uint32_t>(tasks[current_task_index].stack_pointer);
}

/* ---- Context switch: assembly half ---------------------------------------
 *
 * On entry the CPU has already pushed R0-R3, R12, LR, PC, xPSR (and, if the
 * task used the FPU, S0-S15 + FPSCR) onto the task's PSP, and LR holds
 * EXC_RETURN for *this* task.
 *
 *   1. R0 = PSP
 *   2. If EXC_RETURN bit 4 is 0, the task has live FPU state: push S16-S31
 *      (the callee-saved FP registers the hardware did not save).
 *   3. Push R4-R11 and EXC_RETURN (LR) onto the task stack.
 *   4. Call pendsv_switch(R0) → R0 = next task's stack pointer.
 *   5. Pop R4-R11 and that task's EXC_RETURN into LR.
 *   6. If its EXC_RETURN says FPU frame, pop S16-S31.
 *   7. PSP = R0; BX LR → CPU pops the hardware frame and resumes the task.
 *
 * The PUSH {R0, R1} / POP pair around the call only exists to keep MSP
 * 8-byte aligned for the C function (AAPCS); the values are not used.
 *
 * `naked`: no compiler prologue/epilogue — we manage every register.
 */
extern "C" __attribute__((naked)) void PendSV_Handler(void)
{
    __asm volatile(
        "MRS     R0, PSP              \n"
        "TST     LR, #0x10            \n"  /* bit4 == 0 → extended (FPU) frame */
        "IT      EQ                   \n"
        "VSTMDBEQ R0!, {S16-S31}      \n"
        "STMDB   R0!, {R4-R11, LR}    \n"

        "PUSH    {R0, R1}             \n"  /* alignment padding for the call */
        "BL      pendsv_switch        \n"  /* R0 = new task stack pointer    */
        "ADD     SP, SP, #8           \n"  /* drop padding (R0 is the result) */

        "LDMIA   R0!, {R4-R11, LR}    \n"
        "TST     LR, #0x10            \n"
        "IT      EQ                   \n"
        "VLDMIAEQ R0!, {S16-S31}      \n"
        "MSR     PSP, R0              \n"
        "BX      LR                   \n");
}

/* ---- First task launch ---------------------------------------------------
 *
 * scheduler_start() runs in Thread mode on the MSP. We want to end up in
 * task 0, in Thread mode, on task 0's PSP, as if PendSV had just restored
 * it. The cleanest way to get there is an exception return — so we raise
 * an exception (SVC #0) just to be able to return from it:
 *
 *   1. Start SysTick; R0 = tasks[0].stack_pointer (top of its fake
 *      software frame)
 *   2. Pop R4-R11 and EXC_RETURN (0xFFFFFFFD from the fake frame) → LR
 *   3. PSP = R0 (now pointing at the fake hardware frame)
 *   4. Reset MSP to the top of RAM (value at vector table [0]): main()'s
 *      stack is never needed again, so give it back to the handlers.
 *   5. BX LR with 0xFFFFFFFD → "return to Thread mode using PSP"; the CPU
 *      pops R0..xPSR from task 0's stack and jumps to its entry function.
 *      Returning with this EXC_RETURN also sets CONTROL.SPSEL = 1, so no
 *      explicit MSR CONTROL is needed.
 */
extern "C" uint32_t svc_first_task_sp(void)
{
    /* SysTick_Config: LOAD = ticks-1, VAL = 0, CLKSOURCE = core clock,
     * TICKINT = 1, ENABLE = 1 (and priority = lowest). We are inside the SVC
     * handler at priority 0, so the first tick cannot be taken until task 0
     * is running. */
    SysTick_Config(SystemCoreClock / TICK_HZ);

    return reinterpret_cast<uint32_t>(tasks[current_task_index].stack_pointer);
}

extern "C" __attribute__((naked)) void SVC_Handler(void)
{
    __asm volatile(
        "BL      svc_first_task_sp    \n"
        "LDMIA   R0!, {R4-R11, LR}    \n"
        "MSR     PSP, R0              \n"

        "LDR     R0, =0xE000ED08      \n"  /* SCB->VTOR                     */
        "LDR     R0, [R0]             \n"  /* vector table address          */
        "LDR     R0, [R0]             \n"  /* [0] = initial MSP (_estack)   */
        "MSR     MSP, R0              \n"
        "ISB                          \n"

        "BX      LR                   \n"
        ".ltorg                       \n");  /* literal pool for the LDR = above */
}

/* ---- System tick ----------------------------------------------------------
 * Runs every 1 ms at the lowest priority.
 *  1. advance the tick counter
 *  2. wake every BLOCKED task whose deadline has passed (sleepers and timed
 *     waits); mark it timed_out so a Semaphore::wait() knows why it woke
 *  3. pend PendSV → time-slice: even a task that never blocks gets switched
 *     out after at most one tick, so nobody can hog the CPU
 */
extern "C" void SysTick_Handler(void)
{
    uint32_t now = ++global_ms_tick;

    for (uint8_t i = 0; i < num_tasks; ++i) {
        /* Per-task critical section: an ISR above us (e.g. DMA done) could
         * hand a semaphore to this very task between our check and our
         * write. Without the guard we would then wrongly flag timed_out. */
        CriticalSection cs;
        TCB &t = tasks[i];
        if (t.state == TaskState::BLOCKED && t.has_deadline && tick_reached(now, t.wake_tick)) {
            t.has_deadline = false;
            t.timed_out    = true;
            t.state        = TaskState::READY;
        }
    }

    SCB->ICSR = SCB_ICSR_PENDSVSET_Msk;
}

/* ---- Panic ---------------------------------------------------------------*/

extern "C" int __io_putchar(int ch);

static void panic_puts(const char *s)
{
    while (*s)
        __io_putchar(*s++);
}

void kernel_panic(const char *what, const char *detail)
{
    __disable_irq();   /* nothing else may run — state is not trustworthy */
    panic_puts("\r\n*** KERNEL PANIC: ");
    panic_puts(what);
    panic_puts(" (");
    panic_puts(detail ? detail : "-");
    panic_puts(") ***\r\n");

    /* Blink LD2 fast so the failure is visible without a terminal. */
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN;
    GPIOA->MODER = (GPIOA->MODER & ~(3U << (5 * 2))) | (1U << (5 * 2));
    while (true) {
        GPIOA->ODR ^= (1U << 5);
        for (volatile uint32_t d = 0; d < 400000; ++d) {}
    }
}
