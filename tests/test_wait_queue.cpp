/* WaitQueue — FIFO of blocked task indices used by Mutex and Semaphore. */
#include "doctest.h"
#include "wait_queue.hpp"

TEST_CASE("pop returns tasks in the order they arrived")
{
    WaitQueue<4> q;
    CHECK(q.empty());
    CHECK(q.push(3));
    CHECK(q.push(1));
    CHECK(q.push(2));
    CHECK(q.size() == 3);
    CHECK(q.pop() == 3);
    CHECK(q.pop() == 1);
    CHECK(q.pop() == 2);
    CHECK(q.pop() == WaitQueue<4>::NONE);
}

TEST_CASE("push refuses duplicates and overflow")
{
    WaitQueue<2> q;
    CHECK(q.push(0));
    CHECK_FALSE(q.push(0));     /* already waiting */
    CHECK(q.push(1));
    CHECK_FALSE(q.push(2));     /* full */
    CHECK(q.size() == 2);
}

TEST_CASE("remove takes a task out of the middle and keeps the order")
{
    WaitQueue<4> q;
    q.push(5); q.push(6); q.push(7);
    CHECK(q.remove(6));
    CHECK_FALSE(q.remove(6));
    CHECK_FALSE(q.contains(6));
    CHECK(q.pop() == 5);
    CHECK(q.pop() == 7);
}
