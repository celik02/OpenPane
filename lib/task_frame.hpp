#ifndef TASK_FRAME_HPP
#define TASK_FRAME_HPP

/* ---------------------------------------------------------------------------
 * task_frame.hpp — build the "fake" initial stack frame for a new task.
 *
 * Portable on purpose: this file only does pointer arithmetic on a uint32_t
 * array, so it compiles on the host (clang++) and is covered by
 * tests/test_task_frame.cpp. The kernel (src/rtos.cpp) calls the same code on
 * the target.
 *
 * Why a fake frame?
 *   PendSV switches tasks by *restoring* a saved context. A task that has
 *   never run has no saved context, so we write one by hand that looks
 *   exactly like what PendSV would have left behind. The first switch into
 *   the task then "returns" into its entry function.
 *
 * Layout written by task_stack_init() (one word per row, top = high address):
 *
 *      top (8-byte aligned)  ──────────────────────────────
 *        hw[7]  xPSR          0x01000000  (Thumb bit set)      ┐
 *        hw[6]  PC            entry & ~1                       │ hardware frame
 *        hw[5]  LR            exit_lr (where a task "returns") │ popped by the CPU
 *        hw[4]  R12           0                                │ on exception
 *        hw[3]  R3            0                                │ return
 *        hw[2]  R2            0                                │
 *        hw[1]  R1            0                                │
 *        hw[0]  R0            arg  (first C argument)          ┘
 *        sw[8]  EXC_RETURN    0xFFFFFFFD                       ┐
 *        sw[7]  R11           0                                │ software frame
 *        ...                                                   │ popped by PendSV
 *        sw[0]  R4            0      <── returned stack ptr    ┘
 *
 * The software frame stores EXC_RETURN as well as R4–R11 because the core has
 * an FPU: a task that has touched a floating-point register is stacked with
 * a larger 26-word frame and EXC_RETURN = 0xFFFFFFED instead of 0xFFFFFFFD.
 * Each task must therefore remember its *own* EXC_RETURN. A brand-new task
 * has not used the FPU yet, so it starts with 0xFFFFFFFD:
 *   "return to Thread mode, use PSP, standard (non-FPU) frame".
 * ------------------------------------------------------------------------- */

#include <stdint.h>
#include <stddef.h>

namespace frame {

constexpr uint32_t XPSR_THUMB          = 0x01000000u; /* EPSR.T — Cortex-M only runs Thumb code */
constexpr uint32_t EXC_RETURN_INITIAL    = 0xFFFFFFFDu; /* Thread mode, PSP, no FPU state.
                                                         * (CMSIS has a macro EXC_RETURN_THREAD_PSP
                                                         * with the same value; a macro would clash
                                                         * with a constant of that name.)          */

constexpr size_t HW_FRAME_WORDS = 8; /* R0-R3, R12, LR, PC, xPSR                  */
constexpr size_t SW_FRAME_WORDS = 9; /* R4-R11 + EXC_RETURN                       */
constexpr size_t TOTAL_WORDS    = HW_FRAME_WORDS + SW_FRAME_WORDS;

/* Word offsets inside the hardware frame (from its lowest address). */
enum HwSlot : size_t { HW_R0 = 0, HW_R1, HW_R2, HW_R3, HW_R12, HW_LR, HW_PC, HW_XPSR };

/* Word offsets inside the software frame. STMDB {R4-R11, LR} stores the
 * lowest-numbered register at the lowest address, so R4 is first. */
enum SwSlot : size_t { SW_R4 = 0, SW_R11 = 7, SW_EXC_RETURN = 8 };

} // namespace frame

/* Write the initial frame below `top` and return the new stack pointer —
 * the value to store in TCB::stack_pointer.
 *
 *   top      one-past-the-end of the task's stack array (stacks grow down)
 *   entry    address of the task function
 *   arg      value the task receives as its void* parameter (goes in R0)
 *   exit_lr  address the task jumps to if its function ever returns
 *
 * Addresses are passed as uint32_t (not pointers) so the same code works on
 * a 64-bit host, where pointers do not fit in a 32-bit stack slot. */
inline uint32_t *task_stack_init(uint32_t *top, uint32_t entry, uint32_t arg, uint32_t exit_lr)
{
    /* AAPCS requires SP to be 8-byte aligned at a public function boundary.
     * The hardware frame is 8 words (32 bytes), so an aligned top gives an
     * aligned SP when the task starts. Round down to be safe. */
    top = reinterpret_cast<uint32_t *>(reinterpret_cast<uintptr_t>(top) & ~uintptr_t(7));

    uint32_t *hw = top - frame::HW_FRAME_WORDS;
    hw[frame::HW_R0]   = arg;
    hw[frame::HW_R1]   = 0;
    hw[frame::HW_R2]   = 0;
    hw[frame::HW_R3]   = 0;
    hw[frame::HW_R12]  = 0;
    hw[frame::HW_LR]   = exit_lr;
    /* A Thumb function pointer has bit 0 set (it marks "Thumb code" for BX).
     * The PC slot of an exception frame must have bit 0 clear — the Thumb
     * state comes from xPSR.T instead — so mask it off. */
    hw[frame::HW_PC]   = entry & ~1u;
    hw[frame::HW_XPSR] = frame::XPSR_THUMB;

    uint32_t *sw = hw - frame::SW_FRAME_WORDS;
    for (size_t i = frame::SW_R4; i <= frame::SW_R11; ++i)
        sw[i] = 0;
    sw[frame::SW_EXC_RETURN] = frame::EXC_RETURN_INITIAL;

    return sw;
}

#endif /* TASK_FRAME_HPP */
