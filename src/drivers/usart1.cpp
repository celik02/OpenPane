/* ---------------------------------------------------------------------------
 * usart1.cpp — ESP8266 UART: IRQ RX into a ring buffer, DMA TX.
 * References: RM0390 §25 (USART), §9 (DMA2 request mapping).
 * ------------------------------------------------------------------------- */

#include "drivers/usart1.hpp"
#include "drivers/clock.hpp"
#include "drivers/gpio.hpp"
#include "ring_buffer.hpp"
#include "sync.hpp"
#include "stm32f4xx.h"

static RingBuffer<2048>  rx_ring;
static Semaphore         sem_rx(0, 1);        /* "at least one new byte"  */
static Semaphore         sem_tx_done(0, 1);
static Mutex             tx_mutex;            /* one writer at a time     */
static volatile uint32_t rx_dropped  = 0;
static volatile uint32_t rx_overruns = 0;

/* Both ISRs call Semaphore::signal(), so both must be in the kernel-aware
 * priority range. RX gets the more urgent of the two: at 115200 baud a new
 * byte arrives every 87 µs and must be read from DR before the next one. */
static constexpr uint32_t RX_IRQ_PRIORITY = 5;
static constexpr uint32_t TX_IRQ_PRIORITY = 7;

void usart1_init(uint32_t baud)
{
    gpio_alternate(GPIOA, 9, 7);
    gpio_alternate(GPIOA, 10, 7);
    /* Pull-up on RX: keeps the line idle-high (no false start bits) when the
     * ESP8266 is unplugged or held in reset. PUPDR works in AF mode too. */
    GPIOA->PUPDR = (GPIOA->PUPDR & ~(3U << (10 * 2))) | (1U << (10 * 2));

    RCC->APB2ENR |= RCC_APB2ENR_USART1EN;
    RCC->AHB1ENR |= RCC_AHB1ENR_DMA2EN;

    /* USART1 is on APB2 (84 MHz): 84e6 / 115200 = 729.2 → 729, 0.03 % error. */
    USART1->CR1 = 0;
    USART1->BRR = (clock_pclk2_hz() + baud / 2U) / baud;
    USART1->CR3 = USART_CR3_DMAT;              /* TX requests go to DMA      */
    USART1->CR1 = USART_CR1_TE | USART_CR1_RE | USART_CR1_RXNEIE | USART_CR1_UE;

    NVIC_SetPriority(USART1_IRQn, RX_IRQ_PRIORITY);
    NVIC_EnableIRQ(USART1_IRQn);
    NVIC_SetPriority(DMA2_Stream7_IRQn, TX_IRQ_PRIORITY);
    NVIC_EnableIRQ(DMA2_Stream7_IRQn);
}

extern "C" void USART1_IRQHandler(void)
{
    uint32_t sr = USART1->SR;

    /* RXNE: a byte is waiting in DR. Reading DR clears RXNE.
     * ORE (overrun) is cleared by the same SR-then-DR read sequence; if we
     * did not read DR here, ORE would keep the interrupt firing forever. */
    if (sr & (USART_SR_RXNE | USART_SR_ORE)) {
        uint8_t b = static_cast<uint8_t>(USART1->DR);
        if (sr & USART_SR_ORE)
            rx_overruns = rx_overruns + 1;
        if (!rx_ring.push(b))
            rx_dropped = rx_dropped + 1;
        sem_rx.signal();
    }
}

int usart1_read_byte(uint32_t timeout_ms)
{
    uint8_t b;
    while (true) {
        if (rx_ring.pop(b))
            return b;
        /* Ring empty: sleep until the ISR signals or the timeout expires.
         * The semaphore is binary, so it may be "stale" (set by a byte we
         * already popped) — that only costs one extra loop iteration. */
        if (timeout_ms == 0 || !sem_rx.wait(timeout_ms))
            return rx_ring.pop(b) ? b : -1;
    }
}

void usart1_flush_rx(void) { rx_ring.clear(); }
uint32_t usart1_rx_dropped(void)  { return rx_dropped; }
uint32_t usart1_rx_overruns(void) { return rx_overruns; }

void usart1_write(const uint8_t *data, size_t len)
{
    if (len == 0)
        return;
    LockGuard guard(tx_mutex);

    DMA_Stream_TypeDef *s = DMA2_Stream7;
    while (len > 0) {
        uint16_t chunk = len > 0xFFFF ? 0xFFFF : static_cast<uint16_t>(len);

        s->CR &= ~DMA_SxCR_EN;
        while (s->CR & DMA_SxCR_EN) {}
        DMA2->HIFCR = DMA_HIFCR_CTCIF7 | DMA_HIFCR_CHTIF7 | DMA_HIFCR_CTEIF7
                    | DMA_HIFCR_CDMEIF7 | DMA_HIFCR_CFEIF7;

        /* Clear TC in the USART so we can wait for "last bit sent" below. */
        USART1->SR &= ~USART_SR_TC;

        s->PAR  = reinterpret_cast<uint32_t>(&USART1->DR);
        s->M0AR = reinterpret_cast<uint32_t>(data);
        s->NDTR = chunk;
        s->FCR  = 0;
        s->CR   = (4U << DMA_SxCR_CHSEL_Pos)     /* channel 4 = USART1_TX */
                | (1U << DMA_SxCR_DIR_Pos)       /* memory → peripheral   */
                | DMA_SxCR_MINC | DMA_SxCR_TCIE | DMA_SxCR_TEIE;
        s->CR  |= DMA_SxCR_EN;

        sem_tx_done.wait();
        /* As with SPI, DMA-complete fires when the last byte entered DR.
         * USART TC means the stop bit has actually left the pin. */
        while (!(USART1->SR & USART_SR_TC)) {}

        data += chunk;
        len  -= chunk;
    }
}

extern "C" void DMA2_Stream7_IRQHandler(void)
{
    if (DMA2->HISR & (DMA_HISR_TCIF7 | DMA_HISR_TEIF7)) {
        DMA2->HIFCR = DMA_HIFCR_CTCIF7 | DMA_HIFCR_CTEIF7;
        sem_tx_done.signal();
    }
}
