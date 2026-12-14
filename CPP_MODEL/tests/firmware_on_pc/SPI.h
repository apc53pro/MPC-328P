// Two 23K256 SRAMs on the SPI bus, including their status register modes.
#ifndef FIRMWARE_ON_PC_SPI_H
#define FIRMWARE_ON_PC_SPI_H

#include <stdint.h>

enum { MSBFIRST, SPI_MODE0 };
struct SPISettings { SPISettings(uint32_t, int, int) {} };
struct SpiBus {
    void begin() {}
    void beginTransaction(SPISettings);
    uint8_t transfer(uint8_t value);
    void endTransaction();
};
extern SpiBus SPI;

#endif
