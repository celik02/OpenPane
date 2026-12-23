/* Phase 3 / Layer 3 — reconnect backoff. */
#include "doctest.h"
#include "backoff.hpp"

TEST_CASE("doubles from base and saturates at max")
{
    Backoff b(1000, 60000);
    uint32_t expect[] = {1000, 2000, 4000, 8000, 16000, 32000, 60000, 60000};
    for (uint32_t e : expect) CHECK(b.next() == e);
}

TEST_CASE("reset starts over")
{
    Backoff b(500, 4000);
    b.next(); b.next(); b.next();
    b.reset();
    CHECK(b.next() == 500);
}

TEST_CASE("jitter stays within +/- pct and actually varies")
{
    Backoff b(10000, 10000, 20, 42);
    bool varied = false;
    uint32_t first = b.next();
    for (int i = 0; i < 200; ++i) {
        uint32_t d = b.next();
        CHECK(d >= 8000);
        CHECK(d <= 12000);
        varied |= (d != first);
    }
    CHECK(varied);
}

TEST_CASE("max that is not a power-of-two multiple of base is respected")
{
    Backoff b(3000, 10000);
    CHECK(b.next() == 3000);
    CHECK(b.next() == 6000);
    CHECK(b.next() == 10000);
    CHECK(b.next() == 10000);
}
