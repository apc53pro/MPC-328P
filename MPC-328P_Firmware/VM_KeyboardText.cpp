#include "VM_KeyboardText.h"

#include "PS2_KB.h"
#include <Arduino.h>
#include <avr/pgmspace.h>

namespace {

struct KeyMapping
{
  uint16_t scanCode;
  uint8_t plain;
  uint8_t shifted;
};

constexpr uint8_t Escape = 0x1B;

const KeyMapping keyMappings[] PROGMEM = {
  {0x45, '0', ')'}, {0x16, '1', 0},   {0x1E, '2', 0},   {0x26, '3', 0},
  {0x25, '4', 0},   {0x2E, '5', 0},   {0x36, '6', 0},   {0x3D, '7', 0},
  {0x3E, '8', '*'}, {0x46, '9', '('}, {0x55, '\n', '+'}, {0x4E, '-', 0},
  {0x4A, '/', 0},   {0x51, '/', 0},   {0x49, '.', 0},   {0x41, ',', 0},
  {0x29, ' ', ' '},
  {0x5A, '\n', '\n'}, {0x66, '\b', '\b'}, {0x76, Escape, Escape},

  // Numeric keypad, independent of Num Lock and Shift.
  {0x70, '0', '0'}, {0x69, '1', '1'}, {0x72, '2', '2'}, {0x7A, '3', '3'},
  {0x6B, '4', '4'}, {0x73, '5', '5'}, {0x74, '6', '6'}, {0x6C, '7', '7'},
  {0x75, '8', '8'}, {0x7D, '9', '9'}, {0x79, '+', '+'}, {0x7B, '-', '-'},
  {0x7C, '*', '*'}, {0x71, '.', '.'}, {0x6D, '.', '.'},
  {PS2_KEY_EXTENDED | 0x4A, '/', '/'}, {PS2_KEY_EXTENDED | 0x5A, '\n', '\n'},
};

constexpr uint8_t KeyCount = sizeof(keyMappings) / sizeof(keyMappings[0]);
uint8_t latchedKeys[(KeyCount + 7) / 8];

uint8_t read_ascii()
{
  for (;;) {
    const bool shifted = ps2_keyboard_key_down(0x12) || ps2_keyboard_key_down(0x59);
    uint8_t character = 0;

    for (uint8_t i = 0; i < KeyCount; ++i) {
      const KeyMapping &key = keyMappings[i];
      uint8_t &latched = latchedKeys[i >> 3];
      const uint8_t mask = 1u << (i & 7);

      if (!ps2_keyboard_key_down(pgm_read_word(&key.scanCode))) {
        latched &= ~mask;
        continue;
      }
      if (latched & mask) continue;

      const uint8_t mapped = pgm_read_byte(shifted ? &key.shifted : &key.plain);
      // Leave other new presses available for the next call, while still
      // clearing releases throughout the table on this pass.
      if (mapped && character) continue;
      latched |= mask;
      if (mapped) character = mapped;
    }

    if (character) return character;
  }
}

} // namespace

uint16_t vm_keyboard_read_line(uint8_t *buffer, uint16_t capacity)
{
  if (capacity == 0) return 0;

  uint16_t length = 0;
  for (;;) {
    const uint8_t character = read_ascii();
    switch (character) {
      case '\n':
        buffer[length] = 0;
        Serial.write(character);
        return length;
      case '\b':
        if (length) {
          --length;
          Serial.write('\b');
          Serial.write(' ');
          Serial.write('\b');
        }
        break;
      case Escape:
        length = 0;
        Serial.write('\r');
        Serial.write('\n');
        break;
      default:
        if (length + 1 < capacity) {
          buffer[length++] = character;
          Serial.write(character);
        } else {
          Serial.write('\a');
        }
        break;
    }
  }
}
