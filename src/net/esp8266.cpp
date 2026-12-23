/* ---------------------------------------------------------------------------
 * esp8266.cpp — binds the portable AtEngine to USART1 and the EN pin.
 * ------------------------------------------------------------------------- */

#include "net/esp8266.hpp"
#include "drivers/gpio.hpp"
#include "drivers/usart1.hpp"
#include "rtos.hpp"

static constexpr uint8_t PIN_EN = 8;   /* PA8 */

void Esp8266Transport::write(const uint8_t *data, size_t len) { usart1_write(data, len); }
int  Esp8266Transport::read_byte(uint32_t timeout_ms)         { return usart1_read_byte(timeout_ms); }
uint32_t Esp8266Transport::now_ms()                           { return kernel_ticks(); }

void esp8266_hw_init(void)
{
    gpio_output(GPIOA, PIN_EN);
    gpio_clear(GPIOA, PIN_EN);
    usart1_init(115200);
}

void esp8266_hard_reset(void)
{
    gpio_clear(GPIOA, PIN_EN);
    task_delay(100);
    usart1_flush_rx();
    gpio_set(GPIOA, PIN_EN);
    /* The module now prints its ROM boot log at 74880 baud (garbage at
     * 115200) followed by "ready". The caller waits for "ready". */
}
