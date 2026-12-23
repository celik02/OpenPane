/* Phase 1 / Layer 2 — verify the fake initial stack frame byte for byte.
 * The kernel relies on this layout matching what PendSV_Handler pops. */
#include "doctest.h"
#include "task_frame.hpp"

using namespace frame;

namespace {
constexpr uint32_t ENTRY   = 0x08001235;  /* Thumb function pointer: bit 0 set */
constexpr uint32_t ARG     = 0xCAFEF00D;
constexpr uint32_t EXIT_LR = 0x08000F01;

struct Fixture {
    alignas(8) uint32_t stack[64];
    uint32_t *top = stack + 64;
    uint32_t *sp;
    Fixture()
    {
        for (auto &w : stack) w = 0xA5A5A5A5;   /* detect stray writes */
        sp = task_stack_init(top, ENTRY, ARG, EXIT_LR);
    }
    uint32_t *hw() { return sp + SW_FRAME_WORDS; }
};
} // namespace

TEST_CASE_FIXTURE(Fixture, "stack pointer sits exactly 17 words below the top")
{
    CHECK(top - sp == TOTAL_WORDS);
    CHECK(TOTAL_WORDS == 17);
}

TEST_CASE_FIXTURE(Fixture, "hardware frame: xPSR has only the Thumb bit")
{
    CHECK(hw()[HW_XPSR] == 0x01000000u);
}

TEST_CASE_FIXTURE(Fixture, "hardware frame: PC is the entry with bit 0 cleared")
{
    CHECK(hw()[HW_PC] == (ENTRY & ~1u));
    CHECK((hw()[HW_PC] & 1u) == 0);
}

TEST_CASE_FIXTURE(Fixture, "hardware frame: LR is the task-exit trap, R0 is the argument")
{
    CHECK(hw()[HW_LR] == EXIT_LR);
    CHECK(hw()[HW_R0] == ARG);
    CHECK(hw()[HW_R1] == 0);
    CHECK(hw()[HW_R2] == 0);
    CHECK(hw()[HW_R3] == 0);
    CHECK(hw()[HW_R12] == 0);
}

TEST_CASE_FIXTURE(Fixture, "software frame: R4-R11 are zero")
{
    for (size_t i = SW_R4; i <= SW_R11; ++i) {
        CAPTURE(i);
        CHECK(sp[i] == 0);
    }
}

TEST_CASE_FIXTURE(Fixture, "software frame: saved EXC_RETURN is 0xFFFFFFFD (Thread, PSP, no FPU)")
{
    CHECK(sp[SW_EXC_RETURN] == 0xFFFFFFFDu);
}

TEST_CASE_FIXTURE(Fixture, "nothing below the frame is touched")
{
    for (uint32_t *p = stack; p < sp; ++p)
        CHECK(*p == 0xA5A5A5A5u);
}

TEST_CASE("misaligned top is rounded down to 8 bytes")
{
    alignas(8) uint32_t stack[64] = {};
    uint32_t *top = stack + 63;               /* only 4-byte aligned */
    uint32_t *sp  = task_stack_init(top, ENTRY, 0, EXIT_LR);
    uint32_t *hw  = sp + SW_FRAME_WORDS;
    CHECK(reinterpret_cast<uintptr_t>(hw) % 8 == 0);
    CHECK(stack[63] == 0);                    /* slot above the aligned top untouched */
    CHECK(hw[HW_XPSR] == XPSR_THUMB);
}
