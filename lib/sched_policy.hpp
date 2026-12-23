#ifndef SCHED_POLICY_HPP
#define SCHED_POLICY_HPP

/* ---------------------------------------------------------------------------
 * sched_policy.hpp — the *decisions* the scheduler makes, without any
 * hardware access, so they can be unit-tested on the host
 * (tests/test_sched_policy.cpp).
 *
 *   - pick_next_task(): round-robin choice of the next task to run
 *   - tick_reached():   wrap-safe "has this deadline passed?" comparison
 * ------------------------------------------------------------------------- */

#include <stdint.h>

enum class TaskState : uint8_t {
    UNUSED,   /* TCB slot not created yet                                   */
    READY,    /* runnable, waiting for its turn                             */
    RUNNING,  /* currently on the CPU (exactly one task at a time)          */
    BLOCKED,  /* sleeping (task_delay) or waiting on a Mutex/Semaphore      */
};

inline bool task_is_runnable(TaskState s)
{
    return s == TaskState::READY || s == TaskState::RUNNING;
}

/* Round-robin: starting with the task *after* `current`, return the index of
 * the first runnable task. The idle task is skipped during the search and is
 * returned only when no other task can run.
 *
 * If `current` itself is still runnable and nobody else is, it is picked
 * again (the loop wraps all the way around to it).
 *
 *   states      state of every TCB slot
 *   count       number of slots in `states`
 *   current     index of the task that is running now
 *   idle_index  index of the idle task (never BLOCKED)
 */
inline uint8_t pick_next_task(const TaskState *states, uint8_t count,
                              uint8_t current, uint8_t idle_index)
{
    for (uint8_t i = 1; i <= count; ++i) {
        uint8_t candidate = static_cast<uint8_t>((current + i) % count);
        if (candidate == idle_index)
            continue;
        if (task_is_runnable(states[candidate]))
            return candidate;
    }
    return idle_index;
}

/* True once `now` has reached `deadline`, even across the 32-bit wrap.
 *
 * A plain `now >= deadline` breaks after ~49.7 days of 1 ms ticks: if
 * deadline = 0xFFFFFFF0 + 0x20 it wraps to 0x10, and `now >= 0x10` is
 * already true while `now` is still 0xFFFFFFF5. Subtracting and looking at
 * the sign works as long as the delay is shorter than 2^31 ticks (~24 days).
 * This is the same trick the Linux kernel uses in time_after(). */
inline bool tick_reached(uint32_t now, uint32_t deadline)
{
    return static_cast<int32_t>(now - deadline) >= 0;
}

#endif /* SCHED_POLICY_HPP */
