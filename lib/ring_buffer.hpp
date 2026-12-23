#ifndef RING_BUFFER_HPP
#define RING_BUFFER_HPP

/* ---------------------------------------------------------------------------
 * ring_buffer.hpp — lock-free single-producer / single-consumer byte FIFO.
 *
 * The classic UART receive buffer: the RX interrupt pushes bytes, one task
 * pops them. No locks are needed because:
 *
 *   - only the producer (ISR) ever writes head_
 *   - only the consumer (task) ever writes tail_
 *   - each side reads the other's index, and a 32-bit aligned load/store is
 *     atomic on Cortex-M
 *
 * Indices run freely (they are never wrapped back to 0); the slot is
 * index & (N-1). With N a power of two, head_ - tail_ is always the fill
 * level even after the 32-bit counters wrap — no "one empty slot" trick
 * needed, the full capacity N is usable.
 *
 *   ISR:   if (!rx.push(byte)) overrun++;
 *   task:  uint8_t b; while (rx.pop(b)) handle(b);
 *
 * Memory ordering: on a single-core Cortex-M4 without caches, volatile is
 * enough to keep the compiler from reordering the data write after the
 * index update. (On a multi-core or cached system you would need
 * std::atomic with release/acquire semantics.)
 * ------------------------------------------------------------------------- */

#include <stdint.h>
#include <stddef.h>

template <size_t N>
class RingBuffer {
    static_assert(N >= 2 && (N & (N - 1)) == 0, "N must be a power of two");

public:
    /* Producer side. Returns false (and drops the byte) when full. */
    bool push(uint8_t b)
    {
        uint32_t h = head_;
        if (h - tail_ >= N)
            return false;
        buf_[h & (N - 1)] = b;
        head_ = h + 1;          /* publish only after the data is stored */
        return true;
    }

    /* Consumer side. Returns false when empty. */
    bool pop(uint8_t &out)
    {
        uint32_t t = tail_;
        if (head_ == t)
            return false;
        out   = buf_[t & (N - 1)];
        tail_ = t + 1;
        return true;
    }

    size_t size()     const { return head_ - tail_; }
    bool   empty()    const { return head_ == tail_; }
    bool   full()     const { return size() >= N; }
    static constexpr size_t capacity() { return N; }

    /* Consumer side: discard everything currently buffered. */
    void clear() { tail_ = head_; }

private:
    uint8_t           buf_[N];
    volatile uint32_t head_ = 0;   /* next slot to write (producer) */
    volatile uint32_t tail_ = 0;   /* next slot to read  (consumer) */
};

#endif /* RING_BUFFER_HPP */
