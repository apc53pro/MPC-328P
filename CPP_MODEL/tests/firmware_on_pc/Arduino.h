// Just enough of Arduino to run MPC-328P_Firmware.ino on a PC.
#ifndef FIRMWARE_ON_PC_ARDUINO_H
#define FIRMWARE_ON_PC_ARDUINO_H

#include <stdint.h>
#include <stdio.h>
#include <string>

typedef uint8_t byte;
enum { LOW, HIGH, OUTPUT, PD7 = 7, PB0 = 0 };
#define _BV(bit) (1 << (bit))
#define PROGMEM
#define pgm_read_byte(address) (*(const uint8_t *)(address))

extern uint8_t PORTD, PORTB;
void pinMode(int pin, int mode);
void digitalWrite(int pin, int level);
void delay(unsigned long milliseconds);
unsigned long millis();

struct SerialPort {
    std::string sent;
    void begin(long) {}
    size_t write(uint8_t value) { sent += (char)value; return 1; }
    void print(const char *text) { sent += text; }
    void print(uint32_t value) { sent += std::to_string(value); }
    int read() { return -1; }
    int available() { return 0; }
};
extern SerialPort Serial;

#endif
