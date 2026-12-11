#ifndef MPC_328P_PS2_KB_H
#define MPC_328P_PS2_KB_H

#include <stdint.h>

constexpr uint16_t PS2_KEY_EXTENDED = 0x0100;
constexpr uint16_t PS2_KEY_PRINT_SCREEN = PS2_KEY_EXTENDED | 0x7C;
constexpr uint16_t PS2_KEY_PAUSE = 0x0277;

struct Ps2KeyEvent
{
  uint16_t code;   // Set 2 scan code, with bit 8 set for E0 keys.
  bool released;   // Held keys can send repeated make events.
};

// Listen for Scan Code Set 2 on PD2 (clock) and PD5 (data).
void ps2_keyboard_begin();

// Query the latest held state using Ps2KeyEvent::code, independently of the FIFO.
// Receive errors and keyboard resets clear held keys. Pause always returns false.
bool ps2_keyboard_key_down(uint16_t code);

// Call from foreground code. False means there is no complete event ready.
// Pause produces one make event. Poll regularly to avoid FIFO overrun.
bool ps2_keyboard_read(Ps2KeyEvent &event);

#endif
