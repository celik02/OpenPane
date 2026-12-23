#ifndef NET_ESP8266_HPP
#define NET_ESP8266_HPP

/* ---------------------------------------------------------------------------
 * esp8266.hpp — the hardware side of the ESP8266: UART transport for the
 * AT engine, and the enable/reset pin.
 *
 *   PA8  → ESP CH_PD/EN (or RST): LOW = module off/in reset, HIGH = run
 *
 * Power: the ESP8266 draws ~300 mA peaks while transmitting. Feed it from
 * its own 3.3 V regulator with a 470 µF capacitor, not from the Nucleo's
 * 3V3 pin, or brown-outs will reset it at random.
 * ------------------------------------------------------------------------- */

#include "net/at_engine.hpp"

class Esp8266Transport : public AtTransport {
public:
    void     write(const uint8_t *data, size_t len) override;
    int      read_byte(uint32_t timeout_ms) override;
    uint32_t now_ms() override;
};

void esp8266_hw_init(void);        /* USART1 + EN pin                    */
void esp8266_hard_reset(void);     /* EN low 100 ms, then high           */

#endif /* NET_ESP8266_HPP */
