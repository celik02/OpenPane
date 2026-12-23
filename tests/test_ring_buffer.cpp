/* Phase 3 / Layer 1 — UART RX ring buffer. */
#include "doctest.h"
#include "ring_buffer.hpp"

TEST_CASE("FIFO order and full capacity usable")
{
    RingBuffer<8> rb;
    for (uint8_t i = 0; i < 8; ++i) CHECK(rb.push(i));
    CHECK(rb.full());
    CHECK_FALSE(rb.push(99));                /* 9th byte dropped */
    uint8_t v;
    for (uint8_t i = 0; i < 8; ++i) { CHECK(rb.pop(v)); CHECK(v == i); }
    CHECK_FALSE(rb.pop(v));
    CHECK(rb.empty());
}

TEST_CASE("indices keep working across many wrap-arounds")
{
    RingBuffer<4> rb;
    uint8_t next_in = 0, next_out = 0, v;
    for (int round = 0; round < 1000; ++round) {
        CHECK(rb.push(next_in++));
        CHECK(rb.push(next_in++));
        CHECK(rb.pop(v)); CHECK(v == next_out++);
        CHECK(rb.pop(v)); CHECK(v == next_out++);
    }
    CHECK(rb.size() == 0);
}

TEST_CASE("clear drops buffered data")
{
    RingBuffer<16> rb;
    rb.push(1); rb.push(2);
    rb.clear();
    uint8_t v;
    CHECK_FALSE(rb.pop(v));
}
