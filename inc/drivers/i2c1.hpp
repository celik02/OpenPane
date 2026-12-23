#ifndef DRIVERS_I2C1_HPP
#define DRIVERS_I2C1_HPP

/* ---------------------------------------------------------------------------
 * i2c1.hpp — I2C1 master, polling, 100 kHz.
 *
 *   PB8  SCL  AF4  open-drain
 *   PB9  SDA  AF4  open-drain
 *
 * I2C needs pull-up resistors (2.2k–10k to 3.3 V). Most BME280 breakout
 * boards have them; the internal ~40k pull-ups enabled here are too weak
 * on their own for anything but very short wires.
 *
 * All calls are blocking with a timeout and return false on any error
 * (no ACK, bus stuck). Call from one task only (the sensor task owns I2C1).
 * ------------------------------------------------------------------------- */

#include <stdint.h>
#include <stddef.h>

void i2c1_init(void);

/* Write `reg` then `len` data bytes to 7-bit address `addr`. */
bool i2c1_write_reg(uint8_t addr, uint8_t reg, const uint8_t *data, size_t len);
/* Write `reg`, repeated START, read `len` bytes. */
bool i2c1_read_reg(uint8_t addr, uint8_t reg, uint8_t *data, size_t len);

#endif /* DRIVERS_I2C1_HPP */
