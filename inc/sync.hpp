#ifndef SYNC_HPP
#define SYNC_HPP

/* ---------------------------------------------------------------------------
 * sync.hpp — blocking synchronisation primitives for tasks.
 *
 * Both classes follow the same shape:
 *   1. fast path   — try to take the resource without blocking
 *   2. slow path   — inside a CriticalSection: try again, otherwise enqueue
 *                    ourselves in a WaitQueue and mark ourselves BLOCKED
 *   3. leave the CriticalSection and yield; PendSV switches us out
 *   4. whoever releases the resource *hands it directly* to the first
 *      waiter and wakes it — the woken task already owns the resource when
 *      it resumes, so it never has to race for it again
 *
 * Step 2 being inside a CriticalSection is what prevents the classic
 * "lost wake-up": without it, the owner could release the resource between
 * our failed attempt and our BLOCKED write, and nobody would ever wake us.
 * See docs/phase1-rtos.md for a timeline of that bug.
 * ------------------------------------------------------------------------- */

#include <stdint.h>
#include "rtos.hpp"
#include "wait_queue.hpp"

/* ---- Mutex ---------------------------------------------------------------
 * Only one task may hold it at a time. Tasks that call lock() while it is
 * held sleep (no CPU used) until it is handed to them, in FIFO order.
 *
 *   Mutex uart_mutex;
 *   uart_mutex.lock();
 *   printf("...");          // only one task in here at a time
 *   uart_mutex.unlock();
 *
 * Or with the RAII helper:  { LockGuard g(uart_mutex); printf("..."); }
 *
 * Rules:
 *   - Task context only (never from an ISR — an ISR cannot block).
 *   - Only the owner may unlock.
 *   - Not recursive: locking twice from the same task deadlocks.
 *   - No priority inheritance (the scheduler has no priorities yet).
 * ----------------------------------------------------------------------- */
class Mutex {
public:
    void lock();
    bool try_lock();   /* never blocks; true if acquired */
    void unlock();

    static constexpr uint8_t NO_OWNER = 0xFF;
    uint8_t owner() const { return owner_; }

private:
    volatile uint32_t     locked_ = 0;          /* 0 = free, 1 = held */
    volatile uint8_t      owner_  = NO_OWNER;   /* task index of the holder */
    WaitQueue<MAX_TASKS>  waiters_;
};

/* Scope-based lock: locks in the constructor, unlocks in the destructor. */
class LockGuard {
public:
    explicit LockGuard(Mutex &m) : m_(m) { m_.lock(); }
    ~LockGuard() { m_.unlock(); }
    LockGuard(const LockGuard &)            = delete;
    LockGuard &operator=(const LockGuard &) = delete;
private:
    Mutex &m_;
};

/* ---- Semaphore -----------------------------------------------------------
 * Counting semaphore. Two common uses:
 *
 *   1. Resource pool (initial = N): up to N tasks may hold it at once.
 *   2. Event signal (initial = 0, max = 1): an ISR or task calls signal() to
 *      wake a task blocked in wait(). E.g. the DMA-complete ISR signals the
 *      display task; the net task signals the app task when new data arrive.
 *
 * wait(timeout)  take one unit; block up to `timeout` ms if none available.
 *                Returns false on timeout. wait(0) is a non-blocking poll.
 * signal()       give one unit; if a task is waiting, it gets the unit
 *                directly. Safe from ISRs whose priority value is
 *                >= KERNEL_MAX_SYSCALL_PRIORITY.
 *
 * `max_count` caps the count; extra signals are dropped. A binary
 * semaphore (max 1) collapses "data changed" × 5 into a single wake-up.
 * ----------------------------------------------------------------------- */
class Semaphore {
public:
    explicit Semaphore(uint32_t initial = 0, uint32_t max_count = 0xFFFFFFFFu)
        : count_(initial), max_(max_count) {}

    bool wait(uint32_t timeout_ms = WAIT_FOREVER);  /* P / take / down */
    void signal();                                  /* V / give / up   */

    uint32_t count() const { return count_; }

private:
    volatile uint32_t    count_;
    const uint32_t       max_;
    WaitQueue<MAX_TASKS> waiters_;
};

#endif /* SYNC_HPP */
