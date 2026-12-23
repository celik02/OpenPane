# Phase 1 — RTOS Core (completed)

This document explains the finished kernel: what each piece does, why it is
built that way, and which bugs the rewrite fixed. Read it next to the code;
every section names the file to open.

| File | Role |
| --- | --- |
| [inc/rtos.hpp](../inc/rtos.hpp), [src/rtos.cpp](../src/rtos.cpp) | task table, scheduler, SVC launch, PendSV switch, SysTick |
| [inc/sync.hpp](../inc/sync.hpp), [src/sync.cpp](../src/sync.cpp) | `Mutex`, `LockGuard`, `Semaphore` (with timeout) |
| [inc/critical.hpp](../inc/critical.hpp) | `CriticalSection` (BASEPRI-based, RAII) |
| [inc/kernel_config.hpp](../inc/kernel_config.hpp) | `MAX_TASKS`, priorities, stack canary values |
| [lib/task_frame.hpp](../lib/task_frame.hpp) | builds the fake initial stack frame (host-tested) |
| [lib/sched_policy.hpp](../lib/sched_policy.hpp) | round-robin choice + wrap-safe deadline compare (host-tested) |
| [lib/wait_queue.hpp](../lib/wait_queue.hpp) | FIFO of blocked tasks (host-tested) |
| [src/fault_handlers.cpp](../src/fault_handlers.cpp) | prints CFSR/HFSR/PC on any fault |
| [src/drivers/clock.cpp](../src/drivers/clock.cpp) | HSI → PLL → 84 MHz |
| [src/logger.cpp](../src/logger.cpp) | mutex-protected `log_printf` |

---

## 1. The big picture

```
              ┌──────────── Thread mode, PSP ─────────────┐
 main()       │  status   blink   producer   consumer  idle│
   │          └────▲────────▲────────▲──────────▲──────▲──┘
   │ SVC #0        │ exception return (BX LR with EXC_RETURN)
   ▼               │
 SVC_Handler ──────┘ first launch only
 SysTick_Handler   every 1 ms: tick++, wake sleepers, pend PendSV
 PendSV_Handler    save current → pendsv_switch() → restore next
              └──────────── Handler mode, MSP ────────────┘
```

* **Tasks** run in Thread mode on their own stack (the PSP).
* **Handlers** (SysTick, PendSV, SVC, peripheral ISRs) run on the main stack
  (the MSP).
* A task never calls the scheduler directly. It *pends* PendSV, and the
  hardware runs PendSV once nothing more urgent is active.

## 2. Creating a task — `task_create()`

Stacks are now ordinary static arrays declared in `main.cpp`:

```cpp
alignas(8) static uint32_t blink_stack[128];
task_create("blink", blink_task, nullptr, blink_stack, 128);
```

The old `memory_map.h` carved stacks out of the top of SRAM by address. That
worked, but the linker had no idea those bytes were in use: heap growth or
`.bss` growth could silently overlap a task stack, and the MSP started in
the same place as task 1's stack (which is why `init_scheduler_stack()`
existed). With arrays, the linker accounts for every byte and fails the
build if RAM runs out (`--print-memory-usage` shows the totals).

`task_create()`:

1. fills the stack with `0xA5A5A5A5` (for the high-water mark),
2. writes the canary `0xDEADBEEF` to the lowest word,
3. calls `task_stack_init()` to plant the fake frame (next section),
4. marks the TCB `READY`.

## 3. The fake initial frame — `lib/task_frame.hpp`

PendSV switches tasks by *restoring* a saved context, so a task that has
never run needs a context planted by hand. After `task_stack_init()` the
stack looks like this (high address on top):

```
 top ─────────────────────────────────── (8-byte aligned)
   xPSR        0x01000000   ┐
   PC          entry & ~1   │
   LR          task_exit_trap│ hardware frame (CPU pops on exception return)
   R12, R3..R1 0            │
   R0          arg          ┘
   EXC_RETURN  0xFFFFFFFD   ┐
   R11 .. R4   0            ┘ software frame (PendSV pops)
 sp ──► (stored in TCB::stack_pointer)
```

Three changes from the first version, each one a real fix:

| Field | Before | Now | Why |
| --- | --- | --- | --- |
| frame LR | `0xFFFFFFFD` | `task_exit_trap` | This slot is the *task's* LR, where it goes if its function returns. `0xFFFFFFFD` is an EXC_RETURN value; as a task LR it jumps to an invalid address. Now a returning task panics with its name. |
| EXC_RETURN | not stored | stored per task | See §5 (FPU). This is where `0xFFFFFFFD` belongs, and it is what the roadmap's "LR = 0xFFFFFFFD" item means. |
| PC | `entry` | `entry & ~1` | Thumb function pointers have bit 0 set. An exception frame's PC must have bit 0 clear (the Thumb state comes from xPSR.T). The old value worked on this core, but the architecture calls it UNPREDICTABLE. |
| R0 | 0 | `arg` | Tasks receive their `void*` argument. |

`tests/test_task_frame.cpp` checks every slot.

## 4. First launch — `scheduler_start()` and `SVC_Handler`

```
scheduler_start()                       (Thread mode, MSP)
  create idle task (last index)
  PendSV, SysTick priority = 15 (lowest)
  tasks[0].state = RUNNING
  SVC #0  ───────────────────────────►  SVC_Handler (Handler mode, MSP)
                                          SysTick_Config()        ← starts ticking now
                                          R0 = tasks[0].stack_pointer
                                          LDMIA R0!, {R4-R11, LR} ← LR = 0xFFFFFFFD
                                          PSP = R0
                                          MSP = vector_table[0]   ← reclaim main()'s stack
                                          BX LR ──► CPU pops R0..xPSR from PSP
                                                    → task 0 starts, Thread mode, PSP
```

Why start SysTick inside the handler? If a tick arrived between
`SysTick_Config()` and `SVC #0`, it would pend PendSV while no task context
exists, and PendSV would "save" registers through a garbage PSP. Inside the
SVC handler (priority 0) SysTick cannot preempt us.

`BX LR` with `0xFFFFFFFD` also sets `CONTROL.SPSEL = 1` (Thread mode uses
PSP), so no explicit `MSR CONTROL` is needed.

## 5. The context switch — `PendSV_Handler` + `pendsv_switch()`

```asm
MRS     R0, PSP              ; R0 = current task's stack
TST     LR, #0x10            ; EXC_RETURN bit 4 == 0 → task used the FPU
IT      EQ
VSTMDBEQ R0!, {S16-S31}      ; …so also save the callee-saved FP registers
STMDB   R0!, {R4-R11, LR}    ; save R4-R11 and this task's EXC_RETURN
PUSH    {R0, R1}             ; keep MSP 8-byte aligned for the C call
BL      pendsv_switch        ; save SP, check canary, pick next → R0 = its SP
ADD     SP, SP, #8
LDMIA   R0!, {R4-R11, LR}    ; restore next task's registers and EXC_RETURN
TST     LR, #0x10
IT      EQ
VLDMIAEQ R0!, {S16-S31}
MSR     PSP, R0
BX      LR                   ; CPU pops the hardware frame → next task runs
```

**Why the FPU lines matter.** The build uses `-mfloat-abi=hard`, so the
compiler may use FPU registers in any task. When a task that has touched
the FPU is interrupted, the CPU pushes a *larger* frame (26 words, including
S0–S15 and FPSCR) and puts `0xFFFFFFED` in LR instead of `0xFFFFFFFD`. The
old handler did `PUSH {LR}` / `POP {LR}` on the MSP: it returned to the
*next* task with the *previous* task's EXC_RETURN. If one task had used the
FPU and the other had not, the CPU would pop the wrong frame size and
resume at a garbage PC. Storing EXC_RETURN on each task's own stack fixes
this. It is the same scheme FreeRTOS uses on the Cortex-M4F.

**Why `PUSH {R0, R1}`.** AAPCS requires SP to be 8-byte aligned when a C
function is called. `PUSH {LR}` alone pushes 4 bytes and breaks that.

`pendsv_switch()` (C) runs inside a `CriticalSection` and:

1. stores the outgoing SP in its TCB,
2. checks the outgoing task's canary and panics with its name on overflow,
3. RUNNING → READY for the outgoing task (if it did not block itself),
4. calls `pick_next_task()` (round-robin, skip BLOCKED, idle as fallback),
5. returns the incoming task's saved SP.

## 6. Time — `SysTick_Handler`, `task_delay()`

```cpp
void task_delay(uint32_t ms) {
    { CriticalSection cs; kernel_block_current(ms); }  // BLOCKED + wake_tick
    kernel_yield();                                     // pend PendSV
}
```

Every tick, SysTick wakes each `BLOCKED` task whose deadline passed and sets
`timed_out = true`, then pends PendSV (time slicing).

**Wrap-safe deadlines.** The old check was `global_ms_tick >= wake_tick`.
After 49.7 days the counter wraps; a deadline computed just before the wrap
becomes a small number, and the check fires immediately. `tick_reached()`
compares `(int32_t)(now - deadline) >= 0` instead, which is correct for any
delay under 2³¹ ms. See the wrap test in `tests/test_sched_policy.cpp`.

**One BLOCKED state, with or without a deadline.** Before, `BLOCKED` meant
both "sleeping" and "waiting for a mutex", and SysTick woke every BLOCKED
task whose `wake_tick` was in the past. Because a mutex waiter's `wake_tick`
was some old value, SysTick woke it on the very next tick: mutex waits
silently became 1 ms polling loops. Now each TCB has `has_deadline`; a
mutex wait sets it to false and only `unlock()` can wake the task.

## 7. Critical sections — `inc/critical.hpp`

```cpp
{
    CriticalSection cs;     // BASEPRI = 5 << 4
    ...                     // SysTick, PendSV and ISRs with priority 5..15 are held off
}                           // previous BASEPRI restored; a pending PendSV fires here
```

Priority map (lower number = more urgent):

```
 0 ─ 4   urgent ISRs     never masked, must NOT call the kernel
 5 ─14   kernel-aware    masked in critical sections, MAY call Semaphore::signal()
 15      SysTick, PendSV
```

`__set_BASEPRI_MAX` only ever raises the mask, so nested sections work.

## 8. Mutex and Semaphore — `src/sync.cpp`

### The lost wake-up bug (fixed)

The first version did this in `lock()`:

```
task A (wants lock)                     task B (holds lock)
-------------------                     -------------------
try_set() fails
                    ── SysTick → PendSV switches to B ──
                                        unlock(): locked = 0
                                                  wake all waiters (A isn't queued yet!)
                    ── switch back to A ──
waiters.push(A)
state = BLOCKED; yield
… nobody will ever unlock again → A sleeps forever
```

(It was hidden by the §6 bug: SysTick woke A anyway on the next tick.)

The fix is to do "try again, else enqueue and block" **atomically**:

```cpp
void Mutex::lock() {
    if (try_lock()) return;                 // fast path, LDREX/STREX, no masking
    {
        CriticalSection cs;
        if (try_lock()) return;             // unlocked meanwhile?
        waiters_.push(me);
        kernel_block_current(WAIT_FOREVER);
    }
    kernel_yield();                         // sleep
    // we own it now — unlock() handed it to us
}
```

### Direct hand-off

`unlock()` no longer frees the lock and wakes everyone to race for it. It
gives ownership straight to the task that has waited longest (FIFO) and
wakes only that task. Benefits: no thundering herd, no starvation, and
the woken task does not need to retry.

### LDREX/STREX retry

`atomic_try_set()` now retries when `STREX` fails. `STREX` fails whenever
*any* exception happened since `LDREX`, even if the lock is still free.
Treating that as "lock is held" would block the caller on a free mutex.

### Semaphore with timeout

```cpp
bool ok = sem.wait(300);   // false after 300 ms without a signal()
sem.wait(0);               // poll, never blocks
sem.signal();              // safe from kernel-aware ISRs
```

A timed wait sets a deadline *and* joins the wait queue. Whichever happens
first wins:

* `signal()` pops the task and calls `kernel_wake()`, which clears
  `timed_out`, so the task returns `true`.
* SysTick reaches the deadline and sets `timed_out = true`; the task removes
  itself from the queue and returns `false`.

Both paths run inside critical sections, so the two can never be half
applied. SysTick takes a short critical section *per task* for this reason.

`Semaphore(initial, max)`: with `max = 1` the semaphore is binary, which is
what event flags like "new content ready" want.

## 9. Stack checking

* **Canary**: `stack[0] = 0xDEADBEEF`, checked on every switch away from a
  task. An overflow triggers `kernel_panic("stack overflow", name)`, which
  prints and blinks LD2 rapidly.
* **High-water mark**: `task_stack_unused_words(i)` counts untouched
  `0xA5A5A5A5` words above the canary. The status task prints free bytes
  per task each second, so you can size stacks from real data.

The canary only catches an overflow that happens to write the lowest word.
A large local array can jump over it. The MPU could guard stacks properly;
that is a good later exercise.

## 10. Faults — `src/fault_handlers.cpp`

Faults now print the fault type, `CFSR`, `HFSR`, `MMFAR`, `BFAR` and the
stacked `PC`/`LR` over USART2, then stop at a `BKPT`. Look up the PC:

```bash
arm-none-eabi-addr2line -e build/dashboard.elf 0x08000abc
```

Divide-by-zero trapping (`CCR.DIV_0_TRP`) is enabled too.

## 11. Clock — 84 MHz

`clock_init_84mhz()` runs HSI (16 MHz) → PLL (M=16, N=336, P=4) → 84 MHz,
with APB1 = 42 MHz and APB2 = 84 MHz, and 2 flash wait states set *before*
switching. The USART2 baud divisor is now computed from the real PCLK1, so
changing clocks no longer breaks the console. SysTick also uses
`SystemCoreClock`, so the tick stays 1 ms.

## 12. Validating on hardware

```bash
make && make flash
screen /dev/tty.usbmodem* 115200      # or: picocom -b 115200 /dev/tty.usbmodem*
```

Expected output:

```
OpenPane booting — SYSCLK 84000000 Hz
[consumer] timeout at tick 300
[producer] item 1 at tick 500
[consumer] got item at tick 500
[status] tick=1000 idle=... free: status=...B blink=...B producer=...B consumer=...B idle=...B
```

* LD2 toggles every 200 ms (2.5 Hz blink).
* Consumer alternates `got` / `timeout`, which shows timed waits working.
* **Mutex demo**: `make clean && make DEMO_NO_MUTEX=1 && make flash`. Lines
  now interleave mid-word. Rebuild without the flag and they come out clean.

GDB checks that are worth doing once:

```
(gdb) p tasks                         # all TCBs
(gdb) x/17xw tasks[1].stack_pointer   # a fresh task's fake frame (before start)
(gdb) p/x $basepri                    # 0x50 inside a CriticalSection
```

## 13. Host unit tests

```bash
make test
```

Builds `tests/*.cpp` + `lib/` with `clang++ -fsanitize=address,undefined`
and runs doctest. The rule from here on is that pure logic goes in `lib/`
with no CMSIS includes, so it can be tested on the PC.

## 14. Known limits / next steps

* No priorities. Round-robin only, so no priority inheritance is needed yet.
* `signal()` does not preempt; the woken task runs on its next turn (≤ 1 ms).
* The canary is a heuristic. The MPU could give a hard stack guard.
* Idle uses WFI. Stop mode + RTC wake-up comes later (Phase 7 in the diagram).
