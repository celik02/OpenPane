/* ---------------------------------------------------------------------------
 * bootloader/main.cpp — the first code that runs after every reset
 * (Phase 6). Lives in flash sectors 0-1 (32 KB) at 0x08000000.
 *
 *   reset
 *     │
 *     ▼
 *   boot_decide()            lib/ota/boot_logic.cpp (unit-tested on the PC)
 *     │  pending update in slot B? → verify → copy to slot A → verify
 *     ▼
 *   slot A valid (header + CRC)?
 *     ├─ yes → write BootInfo for the app, jump to 0x08010000
 *     └─ no  → stay here: print why, blink LD2 fast forever
 *
 * Deliberately minimal: 16 MHz HSI (reset default, no PLL), polled UART,
 * no RTOS, no interrupts. Everything that can go wrong here bricks the
 * board until it is re-flashed with a debugger, so the less code, the
 * better. The bootloader itself is never updated over the air.
 * ------------------------------------------------------------------------- */

#include "stm32f4xx.h"
#include "drivers/flash.hpp"
#include "ota/boot_info.hpp"
#include "ota/boot_logic.hpp"
#include "ota/ota_format.hpp"

/* ---- Tiny polled console on USART2 (ST-LINK virtual COM port) ------------*/

static void uart_init(void)
{
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN;
    RCC->APB1ENR |= RCC_APB1ENR_USART2EN;
    GPIOA->AFR[0] = (GPIOA->AFR[0] & ~(0xFFu << 8)) | (0x77u << 8);   /* PA2/PA3 = AF7 */
    GPIOA->MODER  = (GPIOA->MODER & ~(0xFu << 4)) | (0xAu << 4);      /* alternate     */
    USART2->BRR = (16000000u + 115200u / 2) / 115200u;                /* HSI 16 MHz    */
    USART2->CR1 = USART_CR1_TE | USART_CR1_UE;
}

static void out(const char *s)
{
    for (; *s; ++s) {
        while (!(USART2->SR & USART_SR_TXE)) {}
        USART2->DR = static_cast<uint8_t>(*s);
    }
}

static void out_u32(uint32_t v)
{
    char buf[11];
    int  i = 10;
    buf[i] = '\0';
    do {
        buf[--i] = static_cast<char>('0' + v % 10);
        v /= 10;
    } while (v);
    out(&buf[i]);
}

static void uart_deinit(void)
{
    while (!(USART2->SR & USART_SR_TC)) {}   /* last stop bit out */
    /* Put USART2 and GPIOA back to their reset state so the app starts
     * from the same conditions as without a bootloader. */
    RCC->APB1RSTR |= RCC_APB1RSTR_USART2RST;
    RCC->APB1RSTR &= ~RCC_APB1RSTR_USART2RST;
    RCC->AHB1RSTR |= RCC_AHB1RSTR_GPIOARST;
    RCC->AHB1RSTR &= ~RCC_AHB1RSTR_GPIOARST;
    RCC->APB1ENR &= ~RCC_APB1ENR_USART2EN;
    RCC->AHB1ENR &= ~RCC_AHB1ENR_GPIOAEN;
}

/* ---- Jump ------------------------------------------------------------------
 * A Cortex-M image starts with its vector table: word 0 = initial MSP,
 * word 1 = address of Reset_Handler. To start the app we do by hand what
 * the hardware does at reset: load MSP from word 0, jump to word 1. Before
 * that, VTOR is pointed at the app's table so its interrupts go to its own
 * handlers. */
[[noreturn]] static void jump_to(uint32_t image)
{
    const uint32_t *vt = reinterpret_cast<const uint32_t *>(image);
    uint32_t sp = vt[0];
    uint32_t pc = vt[1];

    __disable_irq();
    SysTick->CTRL = 0;
    for (uint32_t i = 0; i < 8; ++i) {     /* nothing should be on, but be sure */
        NVIC->ICER[i] = 0xFFFFFFFFu;
        NVIC->ICPR[i] = 0xFFFFFFFFu;
    }
    SCB->VTOR = image;
    __DSB();
    __ISB();
    __enable_irq();   /* the app expects PRIMASK = 0, as after a real reset */

    /* Set MSP and branch in one asm block: once MSP changes, the compiler
     * must not touch the old stack again. */
    __asm volatile("msr msp, %0 \n"
                   "bx  %1      \n" ::"r"(sp), "r"(pc) : "memory");
    __builtin_unreachable();
}

static bool vectors_plausible(uint32_t image)
{
    const uint32_t *vt = reinterpret_cast<const uint32_t *>(image);
    bool sp_in_ram  = vt[0] > 0x20000000u && vt[0] <= 0x20020000u;
    bool pc_in_slot = vt[1] >= image && vt[1] < image + ota::SLOT_A_SIZE && (vt[1] & 1u);   /* Thumb */
    return sp_in_ram && pc_in_slot;
}

/* ---- Fallback ------------------------------------------------------------*/

[[noreturn]] static void halt_blinking(void)
{
    out("[boot] no valid application — flash one with `make flash-ota`\r\n");
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN;
    GPIOA->MODER = (GPIOA->MODER & ~(3u << 10)) | (1u << 10);   /* PA5 = LD2 */
    while (true) {
        GPIOA->ODR ^= (1u << 5);
        for (volatile uint32_t i = 0; i < 400000; ++i) {}       /* ~10 Hz at 16 MHz */
    }
}

/* ---- Main ----------------------------------------------------------------*/

int main(void)
{
    uart_init();
    out("\r\n[boot] OpenPane bootloader\r\n");

    BootInfo *bi = boot_info();
    uint32_t boots = (bi->magic == BOOT_INFO_MAGIC) ? bi->boot_count + 1 : 1;

    FlashIoStm32 flash;
    BootDecision d = boot_decide(flash);

    switch (d.update) {
    case BootUpdate::NONE:
        break;
    case BootUpdate::APPLIED:
        out("[boot] update applied: v");
        out_u32(d.new_version);
        out("\r\n");
        break;
    case BootUpdate::REJECTED:
        out("[boot] update in slot B failed verification, discarded\r\n");
        break;
    case BootUpdate::COPY_FAILED:
        out("[boot] copy to slot A failed — will retry on next reset\r\n");
        break;
    }

    bi->magic       = BOOT_INFO_MAGIC;
    bi->update      = static_cast<uint8_t>(d.update);
    bi->new_version = d.new_version;
    bi->boot_count  = boots;

    if (d.slot_a != FwCheck::OK || !vectors_plausible(ota::SLOT_A_ADDR)) {
        out("[boot] slot A: ");
        out(d.slot_a == FwCheck::OK ? "bad vector table" : fw_check_name(d.slot_a));
        out("\r\n");
        /* Slot B is still good: try the copy again — but only a few times,
         * a permanently failing flash would otherwise be erased in a loop
         * (each sector survives ~10 000 erase cycles). */
        if (d.update == BootUpdate::COPY_FAILED && boots < 5)
            NVIC_SystemReset();
        halt_blinking();
    }

    const FirmwareHeader *h =
        reinterpret_cast<const FirmwareHeader *>(ota::SLOT_A_ADDR + ota::HEADER_OFFSET);
    out("[boot] starting v");
    out_u32(h->fw_version);
    out(" (boot #");
    out_u32(boots);
    out(")\r\n");

    uart_deinit();
    jump_to(ota::SLOT_A_ADDR);
}
