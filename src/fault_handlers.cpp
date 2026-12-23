/* ---------------------------------------------------------------------------
 * fault_handlers.cpp — print *why* the CPU faulted instead of spinning in
 * Default_Handler.
 *
 * enable_processor_faults() turns on the separate MemManage, BusFault and
 * UsageFault exceptions (otherwise they all escalate to HardFault). Every
 * handler then dumps:
 *
 *   CFSR   Configurable Fault Status: which exact fault (bit meanings in
 *          PM0214 §4.4.11 — e.g. 0x00020000 = INVSTATE, 0x00010000 = UNDEFINSTR,
 *          0x02000000 = DIVBYZERO, 0x00008200 = precise bus fault + BFAR valid)
 *   HFSR   HardFault Status (FORCED = an escalated configurable fault)
 *   MMFAR / BFAR  faulting data address, if the matching *VALID bit is set
 *   PC     the instruction that faulted (from the stacked exception frame)
 *   LR     the caller of that function
 *
 * Look up PC in build/dashboard.map or with
 *   arm-none-eabi-addr2line -e build/dashboard.elf 0x0800xxxx
 * ------------------------------------------------------------------------- */

#include "stm32f4xx.h"
#include <stdint.h>

extern "C" int __io_putchar(int ch);

static void fault_puts(const char *s)
{
    while (*s)
        __io_putchar(*s++);
}

static void fault_hex(const char *label, uint32_t v)
{
    static const char digits[] = "0123456789ABCDEF";
    fault_puts(label);
    fault_puts("0x");
    for (int shift = 28; shift >= 0; shift -= 4)
        __io_putchar(digits[(v >> shift) & 0xF]);
    fault_puts("\r\n");
}

void enable_processor_faults(void)
{
    SCB->SHCSR |= SCB_SHCSR_USGFAULTENA_Msk     /* UsageFault: undefined instr, bad state */
               |  SCB_SHCSR_BUSFAULTENA_Msk     /* BusFault:   invalid address             */
               |  SCB_SHCSR_MEMFAULTENA_Msk;    /* MemManage:  MPU / XN violations         */

    /* Also trap integer divide-by-zero (otherwise x/0 silently returns 0). */
    SCB->CCR |= SCB_CCR_DIV_0_TRP_Msk;
}

static const char *const fault_names[] = {
    "HardFault", "MemManage fault", "BusFault", "UsageFault",
};

/* `frame` points at the hardware-stacked R0..xPSR of the faulting code;
 * `id` indexes fault_names. */
extern "C" void fault_report(uint32_t *frame, uint32_t id)
{
    __disable_irq();
    fault_puts("\r\n*** ");
    fault_puts(id < 4 ? fault_names[id] : "fault");
    fault_puts(" ***\r\n");
    fault_hex("CFSR  = ", SCB->CFSR);
    fault_hex("HFSR  = ", SCB->HFSR);
    fault_hex("MMFAR = ", SCB->MMFAR);
    fault_hex("BFAR  = ", SCB->BFAR);
    fault_hex("PC    = ", frame[6]);
    fault_hex("LR    = ", frame[5]);
    fault_hex("xPSR  = ", frame[7]);
    while (true) {
        __BKPT(0);   /* halts here if a debugger is attached */
    }
}

/* Each handler works out which stack the faulting code was using:
 * EXC_RETURN bit 2 (in LR) = 0 → MSP (a handler faulted), 1 → PSP (a task).
 * It then jumps to fault_report(frame, id) — a plain branch, because we
 * never return from a fault. */
#define FAULT_HANDLER(handler, id)                                  \
    extern "C" __attribute__((naked)) void handler(void)            \
    {                                                               \
        __asm volatile("TST   LR, #4      \n"                       \
                       "ITE   EQ          \n"                       \
                       "MRSEQ R0, MSP     \n"                       \
                       "MRSNE R0, PSP     \n"                       \
                       "MOVS  R1, #" #id "\n"                       \
                       "B     fault_report\n");                     \
    }

FAULT_HANDLER(HardFault_Handler,  0)
FAULT_HANDLER(MemManage_Handler,  1)
FAULT_HANDLER(BusFault_Handler,   2)
FAULT_HANDLER(UsageFault_Handler, 3)
