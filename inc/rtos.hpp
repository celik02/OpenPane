#ifndef RTOS_HPP
#define RTOS_HPP

/* ---------------------------------------------------------------------------
 * rtos.hpp — public API of the OpenPane kernel.
 *
 * A tiny preemptive, round-robin RTOS for the Cortex-M4:
 *
 *   SysTick (1 ms) ── ticks, wakes sleeping tasks, pends PendSV
 *   PendSV         ── saves the running task, picks the next, restores it
 *   SVC #0         ── launches the very first task
 *
 * Typical start-up (see main.cpp):
 *
 *   static uint32_t blink_stack[256];
 *   task_create("blink", blink_task, nullptr, blink_stack, 256);
 *   scheduler_start();          // never returns
 *
 * Inside a task:
 *   task_delay(100);            // sleep 100 ms; other tasks run meanwhile
 *   task_yield();               // give up the rest of this time slice
 * ------------------------------------------------------------------------- */

#include <stdint.h>
#include "kernel_config.hpp"
#include "sched_policy.hpp"

using TaskFunc = void (*)(void *);

/* Timeout value meaning "block until signalled, however long it takes". */
constexpr uint32_t WAIT_FOREVER = 0xFFFFFFFFu;

/* Task Control Block — everything the kernel knows about one task. */
struct TCB {
    /* MUST stay the first member: the PendSV/SVC assembly reads and writes it
     * at offset 0 via save/get helpers. Points at the saved R4 slot of the
     * task's software frame while the task is not running. */
    volatile uint32_t *stack_pointer;

    TaskFunc           task_func;
    void              *arg;
    const char        *name;
    uint32_t          *stack_base;    /* lowest address of the stack (canary) */
    uint32_t           stack_words;   /* size of the stack array in words     */

    volatile TaskState state;
    volatile bool      has_deadline;  /* wake_tick is armed                  */
    volatile bool      timed_out;     /* last wait ended by timeout          */
    volatile uint32_t  wake_tick;     /* tick at which a BLOCKED task wakes  */
};

/* ---- Task management ---------------------------------------------------- */

/* Register a task. Call before scheduler_start().
 * `stack` must stay valid forever (make it static) and be 8-byte aligned
 * (declare it `alignas(8)`). Returns the task index, or -1 if the table is
 * full or the stack is too small. */
int  task_create(const char *name, TaskFunc func, void *arg,
                 uint32_t *stack, uint32_t stack_words);

/* Create the idle task, start SysTick and launch task 0. Never returns. */
[[noreturn]] void scheduler_start(void);

/* Block the calling task for at least `ms` milliseconds (ticks).
 * task_delay(0) is the same as task_yield(). */
void task_delay(uint32_t ms);

/* Give the CPU to the next ready task right now. */
void task_yield(void);

/* Milliseconds since scheduler_start(). Wraps after ~49.7 days; compare
 * times with tick_reached() (sched_policy.hpp), never with < or >. */
uint32_t kernel_ticks(void);

/* ---- Introspection (for the status task / debugging) -------------------- */
uint8_t     task_count(void);
const char *task_name(uint8_t index);
TaskState   task_state(uint8_t index);
/* Stack words that were never written since the task started. */
uint32_t    task_stack_unused_words(uint8_t index);
/* Number of times the idle task has woken up from WFI. */
uint32_t    kernel_idle_count(void);

/* ---- Kernel internals used by sync.cpp ---------------------------------
 * These are not meant for application code. All of them except
 * kernel_current() and kernel_yield() must be called inside a
 * CriticalSection. */
uint8_t kernel_current(void);
void    kernel_block_current(uint32_t timeout_ms);  /* mark BLOCKED (with deadline) */
void    kernel_wake(uint8_t index);                 /* BLOCKED → READY             */
bool    kernel_current_timed_out(void);             /* did the last block time out? */
void    kernel_yield(void);                         /* pend PendSV                 */

/* Stop everything and print a message. Used for stack overflow and faults. */
[[noreturn]] void kernel_panic(const char *what, const char *detail);

#endif /* RTOS_HPP */
