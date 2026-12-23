#ifndef WAIT_QUEUE_HPP
#define WAIT_QUEUE_HPP

/* ---------------------------------------------------------------------------
 * wait_queue.hpp — FIFO of task indices that are blocked on one object
 * (a Mutex or a Semaphore).
 *
 * It holds plain uint8_t task indices, never touches hardware, and does no
 * locking itself: the caller must hold a CriticalSection. That keeps it
 * host-testable (tests/test_wait_queue.cpp).
 *
 * Capacity: a task can wait on at most one object at a time, so a queue
 * sized to the number of tasks can never overflow. sync.hpp uses
 * WaitQueue<MAX_TASKS> for that reason.
 * ------------------------------------------------------------------------- */

#include <stdint.h>

template <uint8_t N>
class WaitQueue {
public:
    static constexpr uint8_t NONE = 0xFF;

    bool    empty() const { return count_ == 0; }
    uint8_t size()  const { return count_; }

    /* Append at the back. Returns false if full (or already queued). */
    bool push(uint8_t task)
    {
        if (count_ >= N || contains(task))
            return false;
        items_[count_++] = task;
        return true;
    }

    /* Remove and return the task at the front (the one that waited longest),
     * or NONE if empty. FIFO order makes wake-ups fair: nobody starves. */
    uint8_t pop()
    {
        if (count_ == 0)
            return NONE;
        uint8_t front = items_[0];
        shift_down(0);
        return front;
    }

    /* Remove a specific task wherever it is (used when a timed wait expires
     * and the task gives up). Returns false if it was not queued. */
    bool remove(uint8_t task)
    {
        for (uint8_t i = 0; i < count_; ++i) {
            if (items_[i] == task) {
                shift_down(i);
                return true;
            }
        }
        return false;
    }

    bool contains(uint8_t task) const
    {
        for (uint8_t i = 0; i < count_; ++i)
            if (items_[i] == task)
                return true;
        return false;
    }

private:
    /* N is tiny (≤ 8), so shifting is cheaper and simpler than a ring. */
    void shift_down(uint8_t from)
    {
        for (uint8_t i = from + 1; i < count_; ++i)
            items_[i - 1] = items_[i];
        --count_;
    }

    uint8_t items_[N] = {};
    uint8_t count_    = 0;
};

#endif /* WAIT_QUEUE_HPP */
