#include "sync.hpp"
#include "rtos.hpp"
#include "stm32f4xx.h"

static inline void insert_waiter_by_priority(uint8_t *waiters, uint8_t &count, uint8_t task_index)
{
    uint32_t priority = tasks[task_index].priority;
    uint8_t pos = count;

    while (pos > 0 && tasks[waiters[pos - 1]].priority > priority) {
        waiters[pos] = waiters[pos - 1];
        --pos;
    }

    waiters[pos] = task_index;
    ++count;
}

/* ---- Mutex ---------------------------------------------------------------*/

/* Cortex-M4 provides LDREX/STREX — Load/Store Exclusive — for lock-free
 * atomic operations without disabling interrupts.
 *
 * LDREX marks an address in the CPU's "exclusive monitor". Any interrupt or
 * other core access between LDREX and STREX causes STREX to fail (returns 1).
 * On success STREX returns 0 and the write went through atomically.
 * This retry loop is the standard ARM pattern for a compare-and-swap. */
static bool atomic_try_set(volatile uint32_t *addr)
{
    if (__LDREXW(addr) != 0) {  // we want it to be free (0), if it's not, bail immediately
        __CLREX();   /* clear exclusive monitor — we're not going to STREX */
        return false;
    }
    /* __DMB after a successful STREX ensures that all memory writes before
     * the lock acquisition are visible to other observers before any writes
     * inside the critical section. */
    if (__STREXW(1u, addr) != 0) // update it to 1 (locked) if it's still 0, if not, another writer beat us to it
        return false;  /* another writer (e.g. ISR) snuck in between */
    __DMB();
    return true;
}

void Mutex::lock()
{
    while (true) {
        if (atomic_try_set(&locked_)) {
            owner_ = current_task_index;
            owner_base_priority_ = tasks[owner_].priority;
            owner_boosted_ = false;
            return;  /* lock acquired */
        }

        /* Lock is held by another task.
         * Add ourselves to the wait queue if there is room, then sleep.
         * When unlock() wakes us we loop back and try again — the lock may
         * have been grabbed by a higher-priority waiter before we ran. */
        if (waiter_count_ < MAX_WAITERS) {
            insert_waiter_by_priority(waiters_, waiter_count_, current_task_index);

            /* Priority inheritance: if we are higher priority (lower number)
             * than the current owner, temporarily boost the owner's priority
             * to ours so the scheduler runs it instead of starving it behind
             * medium-priority tasks. unlock() restores the original priority. */
            if (owner_ != 0xFF && tasks[current_task_index].priority < tasks[owner_].priority) {
                tasks[owner_].priority = tasks[current_task_index].priority;
                owner_boosted_ = true;
            }

            tasks[current_task_index].state = TaskState::BLOCKED;
            __DSB();  /* ensure state write reaches memory before PendSV fires */
            SCB->ICSR |= SCB_ICSR_PENDSVSET_Msk;  /* yield — switch away now */
            /* execution resumes here after unlock() sets us back to READY */
        }
    }
}

void Mutex::unlock()
{
    /* __DMB before clearing the lock ensures all writes inside the critical
     * section are visible to the next task before it acquires the lock. */
    __DMB();

    /* Restore the owner's original priority before releasing the lock —
     * the boost (if any) only needs to last for the critical section. */
    if (owner_boosted_) {
        tasks[owner_].priority = owner_base_priority_;
        owner_boosted_ = false;
    }

    owner_  = 0xFF;
    locked_ = 0;

    /* Wake only the highest-priority waiter. The queue is kept sorted so
     * index 0 is always the best candidate. */
    if (waiter_count_ > 0) {
        tasks[waiters_[0]].state = TaskState::READY;
        for (uint8_t i = 1; i < waiter_count_; i++)
            waiters_[i - 1] = waiters_[i];
        --waiter_count_;
    }
}

/* ---- Semaphore -----------------------------------------------------------*/

void Semaphore::wait()
{
    while (true) {
        /* Atomically read count and decrement it if > 0.
         * LDREX/STREX loop handles the case where an ISR (e.g. SysTick) or
         * another task calls signal() between our read and our write. */
        int32_t val;
        do {
            val = static_cast<int32_t>(__LDREXW(reinterpret_cast<volatile uint32_t *>(&count_)));
            if (val <= 0) {
                __CLREX();
                break;   /* count is 0 — must block */
            }
        } while (__STREXW(static_cast<uint32_t>(val - 1),
                          reinterpret_cast<volatile uint32_t *>(&count_)) != 0);

        if (val > 0) {
            __DMB();
            return;  /* decremented successfully — resource acquired */
        }

        /* Count was 0 — block until signal() increments it. */
        if (waiter_count_ < MAX_WAITERS)
            insert_waiter_by_priority(waiters_, waiter_count_, current_task_index);

        tasks[current_task_index].state = TaskState::BLOCKED;
        __DSB();
        SCB->ICSR |= SCB_ICSR_PENDSVSET_Msk;
        /* resume here after signal() — loop and try to decrement again */
    }
}

void Semaphore::signal()
{
    /* Atomically increment count. */
    uint32_t val;
    do {
        val = __LDREXW(reinterpret_cast<volatile uint32_t *>(&count_));
    } while (__STREXW(val + 1, reinterpret_cast<volatile uint32_t *>(&count_)) != 0);
    __DMB();

    /* Wake the highest-priority waiter (index 0). */
    if (waiter_count_ > 0) {
        tasks[waiters_[0]].state = TaskState::READY;
        for (uint8_t i = 1; i < waiter_count_; i++)
            waiters_[i - 1] = waiters_[i];
        waiter_count_--;
    }
}
