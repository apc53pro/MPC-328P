// Runs the real firmware sketch on a PC, with simulated SRAM chips and keyboard.
// Usage: firmware_on_pc.exe TEXT_FILE HALTS
// First checks 32-bit and cache reads against single bytes, then types the file
// on the PS/2 keyboard and prints what the board sends.

#include "Arduino.h"
#include "SPI.h"
#include "PS2_KB.h"
#include <fcntl.h>
#include <io.h>
#include <stdlib.h>
#include <vector>

uint8_t PORTD, PORTB;
SerialPort Serial;
SpiBus SPI;

extern "C" uint16_t ps2_abnt2_key(char character, int *shifted);

static void fail(const char *message)
{
    fprintf(stderr, "%s\n", message);
    exit(1);
}

// --- SRAM chips -------------------------------------------------------------

struct Chip {
    uint8_t memory[32768], status;
    uint8_t command;
    uint16_t address;
    unsigned position;

    uint8_t transfer(uint8_t value)
    {
        uint8_t result = 0xFF;
        if(position == 0) command = value;
        else if(command == 0x01) { if(position == 1) status = value; }
        else if(position == 1) address = value << 8;
        else if(position == 2) address |= value;
        else {
            uint8_t &cell = memory[address & 0x7FFF];
            if(command == 0x03) result = cell;
            else if(command == 0x02) cell = value;
            else fail("Unknown SRAM command");
            // Byte mode stays on one address; sequential mode moves on and wraps.
            if((status & 0xC0) == 0x40) address = (address + 1) & 0x7FFF;
        }
        position++;
        return result;
    }
};
static Chip chips[2];
static bool open_transaction;

static bool selected(int chip) { return chip ? !(PORTB & _BV(PB0)) : !(PORTD & _BV(PD7)); }

void SpiBus::beginTransaction(SPISettings)
{
    if(open_transaction || selected(0) || selected(1)) fail("Transaction began with a chip selected");
    open_transaction = true;
    chips[0].position = chips[1].position = 0;
}
uint8_t SpiBus::transfer(uint8_t value)
{
    if(!open_transaction || selected(0) == selected(1)) fail("Transfer without exactly one chip selected");
    return chips[selected(1)].transfer(value);
}
void SpiBus::endTransaction()
{
    if(!open_transaction || selected(0) || selected(1)) fail("Transaction ended with a chip selected");
    open_transaction = false;
}

// --- Board ------------------------------------------------------------------

static unsigned long now;
void pinMode(int, int) {}
void delay(unsigned long milliseconds) { now += milliseconds; }
unsigned long millis() { return now; }
void digitalWrite(int pin, int level)
{
    uint8_t &port = pin == 7 ? PORTD : PORTB;
    if(pin != 7 && pin != 8) return;
    uint8_t bit = pin == 7 ? _BV(PD7) : _BV(PB0);
    port = level ? port | bit : port & ~bit;
}

// --- Keyboard: one key change every two scans, as in the desktop model -------

static std::vector<uint16_t> key_changes;  // 0x8000 marks a release
static size_t next_change;
static unsigned scans;
static bool held[512];

static void type(char character)
{
    static int shift_held;
    int shifted = 0;
    uint16_t code = ps2_abnt2_key(character, &shifted);
    if(!code) fail("No key types this character");
    if(shifted != shift_held) key_changes.push_back(shifted ? 0x12 : 0x8012);
    shift_held = shifted;
    key_changes.push_back(code);
    key_changes.push_back(code | 0x8000);
}

void ps2_keyboard_begin() {}
bool ps2_keyboard_key_down(uint16_t code)
{
    if(code == 0x5A && ++scans % 2 == 0)
    {
        if(next_change < key_changes.size())
        {
            uint16_t change = key_changes[next_change++];
            held[change & 0x1FF] = !(change & 0x8000);
        }
        else if(scans > 2 * key_changes.size() + 1000)
        {
            fwrite(Serial.sent.data(), 1, Serial.sent.size(), stdout);
            fail("The program is still waiting for keys");
        }
    }
    return code < 512 && held[code];
}

#include "MPC-328P_Firmware.ino"

// --- Checks -----------------------------------------------------------------

static void check_bursts()
{
    uint32_t seed = 1;
    uint32_t edges[] = {0, 1, 32764, 32765, 32766, 32767, 32768, 65532, 65533, 65534, 65535, 65536, 70000,
                        0xFFFFFFFC, 0xFFFFFFFD, 0xFFFFFFFE, 0xFFFFFFFF, 32512, 32513, 32767 - 255, 65280, 65281};
    for(uint32_t address = 0; address < 65536; address++) writeByte(address, (address * 2654435761u) >> 24);
    for(int i = 0; i < 20000; i++)
    {
        seed = seed * 1103515245 + 12345;
        uint32_t address = i < (int)(sizeof(edges) / sizeof(edges[0])) ? edges[i] : seed >> 15;
        uint32_t expected = 0;
        for(int n = 0; n < 4; n++) expected = expected << 8 | readByte(address + n);
        if(readWord(address) != expected) fail("readWord differs from readByte");

        uint8_t before[12], after[12];
        for(int n = 0; n < 12; n++) before[n] = readByte(address - 4 + n);
        writeWord(address, seed);
        for(int n = 0; n < 12; n++) after[n] = readByte(address - 4 + n);
        for(int n = 0; n < 12; n++)
        {
            uint32_t place = address - 4 + n;
            uint8_t wanted = n >= 4 && n < 8 && place < 65536 ? seed >> (8 * (7 - n)) : before[n];
            if(after[n] != wanted) fail("writeWord differs from writeByte");
        }

        CACHE_BASE = address;
        UPD_CACHE();
        for(uint32_t n = 0; n < INSTR_CACHE_SIZE; n++)
            if(INSTR_CACHE[n] != readByte(address + n)) fail("The cache differs from readByte");
    }
}

int main(int argc, char **argv)
{
    _setmode(_fileno(stdout), _O_BINARY);
    if(argc != 3) fail("Usage: firmware_on_pc.exe TEXT_FILE HALTS");
    FILE *file = fopen(argv[1], "rb");
    if(!file) fail("Cannot open the text to type");
    for(int c; (c = fgetc(file)) != EOF;) type((char)c);
    fclose(file);

    for(Chip &chip : chips) for(uint8_t &cell : chip.memory) cell = rand();  // as at power-on
    setup();
    if(SRAM_00_SIZE != 32768 || SRAM_01_SIZE != 32768) fail("Wrong SRAM sizes");
    check_bursts();
    Serial.sent.clear();
    for(int halts = atoi(argv[2]); halts; halts--) loop();
    fwrite(Serial.sent.data(), 1, Serial.sent.size(), stdout);
    return 0;
}
