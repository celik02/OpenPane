/* ---------------------------------------------------------------------------
 * sync.cpp — Mutex and Semaphore implementation. See sync.hpp for the
 * contract and docs/phase1-rtos.md for the reasoning.
 * ------------------------------------------------------------------------- */

#include "sync.hpp"
#include "critical.hpp"
#include "stm32f4xx.h"

/* ---- Atomic test-and-set with LDREX/STREX -------------------------------
 *
 * LDREX loads a word and tells the core's "exclusive monitor" to watch it.
 * STREX stores only if nothing broke the reservation since the LDREX — an
 * exception entry/exit clears it — and returns 0 on success, 1 on failure.
 *
 * So the pair gives us an atomic "if (*addr == 0) *addr = 1" without
 * masking interrupts. If STREX fails, the value may still be 0 (we were
 * merely interrupted), so we must retry rather than report "busy" —
 * reporting busy there would make lock() block on a free mutex with nobody
 * left to wake it.
 */
static bool atomic_try_set(volatile uint32_t *addr)
{
    while (true) {
        if (__LDREXW(addr) != 0) {
            __CLREX();          /* drop the reservation; we will not store */
            return false;       /* genuinely held by someone else          */
        }
        if (__STREXW(1u, addr) == 0) {
            /* Acquire barrier: nothing inside the critical region may be
             * observed before the lock is taken. */
            __DMB();
            return true;
        }
        /* STREX failed: interrupted between LDREX and STREX — try again. */
    }
}

/* ---- Mutex ---------------------------------------------------------------*/

bool Mutex::try_lock()
{
    if (atomic_try_set(&locked_)) {
        owner_ = kernel_current();
        return true;
    }
    return false;
}

void Mutex::lock()
{
    /* Fast path: uncontended — no critical section, no kernel involvement. */
    if (try_lock())
        return;

    {
        CriticalSection cs;
        /* Re-check: the holder may have unlocked between the fast path and
         * here. Inside the critical section nothing can change under us, so
         * if it is still held, the holder is guaranteed to see us in the
         * queue when it unlocks. */
        if (try_lock())
            return;
        waiters_.push(kernel_current());
        kernel_block_current(WAIT_FOREVER);
    }
    kernel_yield();

    /* We are running again, which means unlock() handed us the mutex:
     * locked_ is still 1 and owner_ was set to us. Nothing left to do. */
}

void Mutex::unlock()
{
    CriticalSection cs;

    if (owner_ != kernel_current())
        return;   /* not ours — ignore (a real system would assert here) */

    /* Release barrier: everything written while holding the lock must be
     * visible before the next owner can see the lock as theirs. */
    __DMB();

    uint8_t next = waiters_.pop();
    if (next != WaitQueue<MAX_TASKS>::NONE) {
        /* Direct hand-off: ownership moves to the longest waiter without the
         * lock ever becoming free, so a third task cannot sneak in and steal
         * it (which could starve the waiter forever). */
        owner_ = next;
        kernel_wake(next);
    } else {
        owner_  = NO_OWNER;
        locked_ = 0;
    }
}

/* ---- Semaphore -----------------------------------------------------------*/

bool Semaphore::wait(uint32_t timeout_ms)
{
    uint8_t me = kernel_current();
    {
        CriticalSection cs;
        if (count_ > 0) {
            count_ = count_ - 1;
            return true;
        }
        if (timeout_ms == 0)
            return false;             /* polling mode: do not block */
        waiters_.push(me);
        kernel_block_current(timeout_ms);
    }
    kernel_yield();

    /* Woken up — either by signal() (which handed us a unit and cleared
     * timed_out) or by SysTick when the deadline passed. */
    CriticalSection cs;
    if (kernel_current_timed_out()) {
        /* Timed out and nobody handed us a unit: leave the queue so a later
         * signal() does not try to give its unit to a task that stopped
         * waiting. */
        waiters_.remove(me);
        return false;
    }
    return true;
}

void Semaphore::signal()
{
    CriticalSection cs;   /* also makes this safe from kernel-aware ISRs */

    uint8_t next = waiters_.pop();
    if (next != WaitQueue<MAX_TASKS>::NONE) {
        /* Give the unit straight to the waiter; count_ stays unchanged. */
        kernel_wake(next);
    } else if (count_ < max_) {
        count_ = count_ + 1;
    }
    /* We do not force an immediate context switch: the woken task runs on
     * its next round-robin turn (≤ 1 tick away). With priorities, this is
     * where you would pend PendSV if the woken task outranks the current. */
}
