/* Phase 1 / Layer 4 — round-robin choice and wrap-safe deadlines. */
#include "doctest.h"
#include "sched_policy.hpp"

using S = TaskState;

TEST_CASE("round-robin visits every ready task in order")
{
    /* tasks 0..3 + idle at 4 */
    S st[] = {S::RUNNING, S::READY, S::READY, S::READY, S::READY};
    CHECK(pick_next_task(st, 5, 0, 4) == 1);
    CHECK(pick_next_task(st, 5, 1, 4) == 2);
    CHECK(pick_next_task(st, 5, 2, 4) == 3);
    CHECK(pick_next_task(st, 5, 3, 4) == 0);   /* wraps, skipping idle */
}

TEST_CASE("blocked tasks are skipped")
{
    S st[] = {S::RUNNING, S::BLOCKED, S::READY, S::BLOCKED, S::READY};
    CHECK(pick_next_task(st, 5, 0, 4) == 2);
    CHECK(pick_next_task(st, 5, 2, 4) == 0);
}

TEST_CASE("idle runs only when everything else is blocked")
{
    S st[] = {S::BLOCKED, S::BLOCKED, S::BLOCKED, S::BLOCKED, S::READY};
    CHECK(pick_next_task(st, 5, 0, 4) == 4);
    CHECK(pick_next_task(st, 5, 4, 4) == 4);
}

TEST_CASE("leaving idle resumes the rotation at task 0, not task 1")
{
    /* The old code computed (current + i) % (MAX_TASKS-1), which from idle
     * (index 4) started at task 1 and so always skipped task 0 once. */
    S st[] = {S::READY, S::READY, S::BLOCKED, S::BLOCKED, S::RUNNING};
    CHECK(pick_next_task(st, 5, 4, 4) == 0);
}

TEST_CASE("the only runnable task keeps running")
{
    S st[] = {S::BLOCKED, S::RUNNING, S::BLOCKED, S::BLOCKED, S::READY};
    CHECK(pick_next_task(st, 5, 1, 4) == 1);
}

TEST_CASE("idle need not be the last slot")
{
    S st[] = {S::READY, S::READY, S::READY};
    CHECK(pick_next_task(st, 3, 2, 0) == 1);
    CHECK(pick_next_task(st, 3, 1, 0) == 2);
}

TEST_CASE("tick_reached: ordinary comparisons")
{
    CHECK(tick_reached(100, 100));
    CHECK(tick_reached(101, 100));
    CHECK_FALSE(tick_reached(99, 100));
}

TEST_CASE("tick_reached survives the 32-bit wrap")
{
    uint32_t now      = 0xFFFFFFF0u;
    uint32_t deadline = now + 0x20;            /* wraps to 0x10 */
    CHECK(deadline == 0x10u);
    CHECK_FALSE(tick_reached(now, deadline));  /* naive now >= deadline says true! */
    CHECK_FALSE(tick_reached(0xFFFFFFFFu, deadline));
    CHECK_FALSE(tick_reached(0x0Fu, deadline));
    CHECK(tick_reached(0x10u, deadline));
    CHECK(tick_reached(0x11u, deadline));
}
