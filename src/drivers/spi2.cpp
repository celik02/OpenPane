/* ---------------------------------------------------------------------------
 * spi2.cpp — SPI2 + DMA1 Stream 4. References: RM0390 §26 (SPI), §9 (DMA).
 *
 * The DMA flow, step by step:
 *
 *   task: spi2_write_dma(buf, n)
 *           ├─ disable stream, wait EN=0, clear stream-4 flags
 *           ├─ PAR = &SPI2->DR, M0AR = buf, NDTR = n
 *           ├─ CR: channel 0, mem→periph, MINC, byte size, TC interrupt
 *           └─ EN = 1  ─────────► DMA copies one byte into SPI2->DR every
 *                                 time SPI raises TXE, with no CPU involved
 *   task: spi2_dma_wait()  → blocks on sem_dma_done (CPU runs other tasks)
 *
 *   DMA1_Stream4_IRQHandler (after the last byte was *written to DR*)
 *           ├─ clear TCIF4
 *           └─ sem_dma_done.signal()   → task becomes READY
 *
 *   task (resumes): wait TXE=1 and BSY=0 — the final byte is still being
 *                   clocked out when TC fires; raising CS now would cut it.
 * ------------------------------------------------------------------------- */

#include "drivers/spi2.hpp"
#include "drivers/gpio.hpp"
#include "sync.hpp"
#include "stm32f4xx.h"

/* Binary semaphore: the ISR signals it once per transfer. */
static Semaphore sem_dma_done(0, 1);

/* Priority 6: inside the "kernel-aware" range (≥ KERNEL_MAX_SYSCALL_PRIORITY)
 * because the ISR calls Semaphore::signal(). */
static constexpr uint32_t DMA_IRQ_PRIORITY = 6;

static void spi2_wait_idle(void)
{
    while (!(SPI2->SR & SPI_SR_TXE)) {}
    while (SPI2->SR & SPI_SR_BSY) {}
}

void spi2_init(void)
{
    gpio_alternate(GPIOB, 13, 5);   /* SCK  */
    gpio_alternate(GPIOB, 15, 5);   /* MOSI */

    RCC->APB1ENR |= RCC_APB1ENR_SPI2EN;
    RCC->AHB1ENR |= RCC_AHB1ENR_DMA1EN;

    /* CR1:
     *   MSTR       master
     *   BR = 011   f_PCLK1 / 16 = 42 MHz / 16 = 2.625 MHz. The UC8179
     *              tolerates much more, but slow-and-sure is good for the
     *              first bring-up with long jumper wires. Try /8 or /4 later.
     *   CPOL=0, CPHA=0 (SPI mode 0): clock idles low, data sampled on the
     *              rising edge — what the panel datasheet specifies.
     *   SSM + SSI  software slave management: we drive CS as a GPIO, so tell
     *              the SPI its internal NSS is permanently high (otherwise
     *              it thinks another master took the bus: MODF fault).
     *   DFF=0      8-bit frames, LSBFIRST=0 → MSB first. */
    SPI2->CR1 = SPI_CR1_MSTR | (3U << SPI_CR1_BR_Pos) | SPI_CR1_SSM | SPI_CR1_SSI;
    SPI2->CR2 = SPI_CR2_TXDMAEN;          /* raise DMA requests on TXE */
    SPI2->CR1 |= SPI_CR1_SPE;

    NVIC_SetPriority(DMA1_Stream4_IRQn, DMA_IRQ_PRIORITY);
    NVIC_EnableIRQ(DMA1_Stream4_IRQn);
}

void spi2_write_byte(uint8_t b)
{
    /* TXDMAEN is set, but DMA only acts while its stream is enabled, so
     * polled writes still work between DMA transfers. */
    while (!(SPI2->SR & SPI_SR_TXE)) {}
    *reinterpret_cast<volatile uint8_t *>(&SPI2->DR) = b;   /* 8-bit access */
    spi2_wait_idle();
}

void spi2_write(const uint8_t *data, size_t len)
{
    for (size_t i = 0; i < len; ++i) {
        while (!(SPI2->SR & SPI_SR_TXE)) {}
        *reinterpret_cast<volatile uint8_t *>(&SPI2->DR) = data[i];
    }
    spi2_wait_idle();
}

void spi2_write_dma(const uint8_t *data, uint16_t len)
{
    DMA_Stream_TypeDef *s = DMA1_Stream4;

    /* A stream can only be configured while disabled. EN reads back 1 until
     * any ongoing transfer has really stopped. */
    s->CR &= ~DMA_SxCR_EN;
    while (s->CR & DMA_SxCR_EN) {}

    /* Stream 4's flags live in the HIGH flag registers (streams 4-7).
     * All must be cleared before re-enabling or the stream refuses to start. */
    DMA1->HIFCR = DMA_HIFCR_CTCIF4 | DMA_HIFCR_CHTIF4 | DMA_HIFCR_CTEIF4
                | DMA_HIFCR_CDMEIF4 | DMA_HIFCR_CFEIF4;

    s->PAR  = reinterpret_cast<uint32_t>(&SPI2->DR);
    s->M0AR = reinterpret_cast<uint32_t>(data);
    s->NDTR = len;
    s->FCR  = 0;                               /* direct mode (no FIFO)     */
    s->CR   = (0U << DMA_SxCR_CHSEL_Pos)       /* channel 0 = SPI2_TX       */
            | (1U << DMA_SxCR_DIR_Pos)         /* 01: memory → peripheral   */
            | DMA_SxCR_MINC                    /* advance through `data`    */
                                               /* PSIZE = MSIZE = 00: bytes */
            | DMA_SxCR_TCIE                    /* interrupt when done       */
            | DMA_SxCR_TEIE;                   /* … or on a transfer error  */
    s->CR  |= DMA_SxCR_EN;                     /* go                        */
}

void spi2_dma_wait(void)
{
    sem_dma_done.wait();
    spi2_wait_idle();
}

extern "C" void DMA1_Stream4_IRQHandler(void)
{
    uint32_t flags = DMA1->HISR;
    if (flags & (DMA_HISR_TCIF4 | DMA_HISR_TEIF4)) {
        DMA1->HIFCR = DMA_HIFCR_CTCIF4 | DMA_HIFCR_CTEIF4;
        /* On a transfer error the stream disables itself; we still signal so
         * the waiting task does not hang — the frame will just look wrong. */
        sem_dma_done.signal();
    }
}
