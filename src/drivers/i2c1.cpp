/* ---------------------------------------------------------------------------
 * i2c1.cpp — STM32F4 I2C v1 peripheral, register level (RM0390 §24).
 *
 * The F4's I2C block is event-driven and fussy about ORDER. A register read:
 *
 *   START ─► SB=1 ─► DR=addr|W ─► ADDR=1 (clear: read SR1 then SR2)
 *         ─► DR=reg ─► BTF=1
 *   START ─► SB=1 ─► DR=addr|R ─► ADDR=1 ─► … receive (see below) … ─► STOP
 *
 * Receiving is the tricky part, because the hardware decides ACK/NACK for
 * a byte *before* you read the previous one. RM0390 §24.3.3 prescribes:
 *
 *   1 byte : ACK=0 before clearing ADDR, then STOP, then wait RXNE, read
 *   2 bytes: POS=1, ACK=0 before clearing ADDR, wait BTF, STOP, read ×2
 *   N > 2  : ACK=1; read until 3 bytes remain; wait BTF; ACK=0; read N-2;
 *            wait BTF; STOP; read N-1, N
 *
 * Every wait has a timeout so a missing sensor cannot hang the task.
 * ------------------------------------------------------------------------- */

#include "drivers/i2c1.hpp"
#include "drivers/clock.hpp"
#include "drivers/gpio.hpp"
#include "rtos.hpp"
#include "stm32f4xx.h"

static constexpr uint32_t TIMEOUT_MS = 10;

static bool wait_sr1(uint32_t mask)
{
    uint32_t start = kernel_ticks();
    while (!(I2C1->SR1 & mask)) {
        if (I2C1->SR1 & I2C_SR1_AF)          /* no ACK from the slave */
            return false;
        if (kernel_ticks() - start > TIMEOUT_MS)
            return false;
    }
    return true;
}

static void clear_addr(void)
{
    (void)I2C1->SR1;
    (void)I2C1->SR2;   /* reading SR1 then SR2 clears ADDR */
}

static bool fail(void)
{
    I2C1->SR1 &= ~I2C_SR1_AF;
    I2C1->CR1 |= I2C_CR1_STOP;
    I2C1->CR1 &= ~I2C_CR1_POS;
    return false;
}

void i2c1_init(void)
{
    static const uint8_t pins[] = {8, 9};   /* SCL, SDA */
    for (uint8_t pin : pins) {
        gpio_alternate(GPIOB, pin, 4);
        GPIOB->OTYPER |= (1U << pin);                                   /* open-drain */
        GPIOB->PUPDR   = (GPIOB->PUPDR & ~(3U << (pin * 2))) | (1U << (pin * 2));
    }

    RCC->APB1ENR  |= RCC_APB1ENR_I2C1EN;
    RCC->APB1RSTR |= RCC_APB1RSTR_I2C1RST;    /* reset the block to a known state */
    RCC->APB1RSTR &= ~RCC_APB1RSTR_I2C1RST;

    uint32_t pclk_mhz = clock_pclk1_hz() / 1000000U;    /* 42 */
    I2C1->CR2   = pclk_mhz;                             /* FREQ field = PCLK1 in MHz */
    /* Standard mode, 100 kHz: T_high = T_low = CCR × T_pclk
     * → CCR = PCLK1 / (2 × 100 kHz) = 42 MHz / 200 kHz = 210 */
    I2C1->CCR   = clock_pclk1_hz() / (2U * 100000U);
    /* Max rise time 1000 ns in standard mode → TRISE = FREQ + 1 */
    I2C1->TRISE = pclk_mhz + 1U;
    I2C1->CR1   = I2C_CR1_PE;
}

static bool start_and_address(uint8_t addr, bool read)
{
    I2C1->CR1 |= I2C_CR1_START;
    if (!wait_sr1(I2C_SR1_SB))
        return false;
    I2C1->DR = static_cast<uint8_t>((addr << 1) | (read ? 1 : 0));
    return wait_sr1(I2C_SR1_ADDR);
}

bool i2c1_write_reg(uint8_t addr, uint8_t reg, const uint8_t *data, size_t len)
{
    if (!start_and_address(addr, false))
        return fail();
    clear_addr();
    I2C1->DR = reg;
    for (size_t i = 0; i < len; ++i) {
        if (!wait_sr1(I2C_SR1_TXE))
            return fail();
        I2C1->DR = data[i];
    }
    if (!wait_sr1(I2C_SR1_BTF))
        return fail();
    I2C1->CR1 |= I2C_CR1_STOP;
    return true;
}

bool i2c1_read_reg(uint8_t addr, uint8_t reg, uint8_t *data, size_t len)
{
    if (len == 0)
        return true;

    /* Phase 1: write the register address. */
    if (!start_and_address(addr, false))
        return fail();
    clear_addr();
    I2C1->DR = reg;
    if (!wait_sr1(I2C_SR1_BTF))
        return fail();

    /* Phase 2: repeated START, then receive. */
    if (len == 2)
        I2C1->CR1 |= I2C_CR1_POS;
    I2C1->CR1 |= I2C_CR1_ACK;
    if (!start_and_address(addr, true))
        return fail();

    if (len == 1) {
        I2C1->CR1 &= ~I2C_CR1_ACK;
        clear_addr();
        I2C1->CR1 |= I2C_CR1_STOP;
        if (!wait_sr1(I2C_SR1_RXNE))
            return fail();
        data[0] = static_cast<uint8_t>(I2C1->DR);
    } else if (len == 2) {
        I2C1->CR1 &= ~I2C_CR1_ACK;
        clear_addr();
        if (!wait_sr1(I2C_SR1_BTF))
            return fail();
        I2C1->CR1 |= I2C_CR1_STOP;
        data[0] = static_cast<uint8_t>(I2C1->DR);
        data[1] = static_cast<uint8_t>(I2C1->DR);
        I2C1->CR1 &= ~I2C_CR1_POS;
    } else {
        clear_addr();
        size_t i = 0;
        while (len - i > 3) {
            if (!wait_sr1(I2C_SR1_RXNE))
                return fail();
            data[i++] = static_cast<uint8_t>(I2C1->DR);
        }
        /* 3 left: N-2 in DR, N-1 in the shift register once BTF is set. */
        if (!wait_sr1(I2C_SR1_BTF))
            return fail();
        I2C1->CR1 &= ~I2C_CR1_ACK;                 /* NACK the last byte */
        data[i++] = static_cast<uint8_t>(I2C1->DR);
        if (!wait_sr1(I2C_SR1_BTF))
            return fail();
        I2C1->CR1 |= I2C_CR1_STOP;
        data[i++] = static_cast<uint8_t>(I2C1->DR);
        data[i++] = static_cast<uint8_t>(I2C1->DR);
    }
    return true;
}
