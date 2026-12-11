#include "PS2_KB.h"

#include <Arduino.h>
#include <avr/interrupt.h>
#include <avr/pgmspace.h>
#include <util/atomic.h>

namespace {

constexpr uint8_t KeyboardPins = _BV(PD2) | _BV(PD5);
constexpr uint16_t KeyCodeCount = 2 * PS2_KEY_EXTENDED;
constexpr uint8_t EventMask = 15;
constexpr uint16_t EventReleased = 0x8000;
constexpr unsigned long EdgeTimeoutUs = 250;
constexpr uint8_t Extended = 1;
constexpr uint8_t Released = 2;
const uint8_t PauseTail[] PROGMEM = {0x14, 0x77, 0xE1, 0xF0, 0x14, 0xF0, 0x77};

volatile uint8_t heldKeys[KeyCodeCount / 8];
volatile uint16_t eventQueue[EventMask + 1];
volatile uint8_t eventHead, eventTail;
volatile bool eventOverrun;

uint8_t frameBit, frameByte, frameParity;
unsigned long lastEdgeUs;

uint8_t prefix, pauseIndex;

void resetKeyState()
{
  prefix = pauseIndex = 0;
  for (volatile uint8_t &byte : heldKeys) byte = 0;
}

void recordEvent(uint16_t code, bool released)
{
  if (code < KeyCodeCount) {
    volatile uint8_t &keys = heldKeys[code >> 3];
    const uint8_t mask = _BV(code & 7);
    if (released) keys &= ~mask;
    else keys |= mask;
  }

  // Track held keys even when the foreground event reader falls behind.
  if (eventOverrun) return;

  const uint8_t next = (eventHead + 1) & EventMask;
  if (next == eventTail) {
    eventOverrun = true;
    return;
  }
  eventQueue[eventHead] = code | (released ? EventReleased : 0);
  eventHead = next;
}

void decode(uint8_t byte)
{
  if (pauseIndex != 0) {
    if (byte == pgm_read_byte(&PauseTail[pauseIndex - 1])) {
      ++pauseIndex;
      if (pauseIndex <= sizeof(PauseTail)) return;

      pauseIndex = 0;
      recordEvent(PS2_KEY_PAUSE, false);
      return;
    }
    pauseIndex = 0;
  }

  switch (byte) {
    case 0xE0:
      prefix = Extended;
      return;
    case 0xF0:
      prefix |= Released;
      return;
    case 0xE1:
      prefix = 0;
      pauseIndex = 1;
      return;
    case 0x00: // Keyboard or receive overrun.
    case 0xAA: // Power-on self-test passed.
    case 0xFC:
    case 0xFD:
    case 0xFF:
      resetKeyState();
      return;
    case 0xEE: // Echo reply.
    case 0xFA: // Command acknowledged.
    case 0xFE: // Resend request.
      prefix = 0;
      return;
  }

  const uint8_t flags = prefix;
  prefix = 0;
  const bool extended = flags & Extended;
  // Keyboards wrap Print Screen and some navigation keys in fake shifts.
  if (extended && (byte == 0x12 || byte == 0x59)) return;

  const uint16_t code = byte | (extended ? PS2_KEY_EXTENDED : 0);
  recordEvent(code, (flags & Released) != 0);
}

} // namespace

ISR(INT0_vect)
{
  const uint8_t high = (PIND & _BV(PD5)) != 0;
  const unsigned long now = micros();
  if (frameBit && now - lastEdgeUs > EdgeTimeoutUs) {
    resetKeyState();
    frameBit = 0;
  }
  lastEdgeUs = now;

  if (frameBit == 0) {
    frameByte = 0;
    frameParity = high << 1; // Bit 1 records an invalid high start bit.
  } else if (frameBit <= 8) {
    frameByte = (frameByte >> 1) | (high << 7);
    frameParity ^= high;
  } else if (frameBit == 9) {
    frameParity ^= high;
  } else {
    if (high && frameParity == 1) decode(frameByte);
    else resetKeyState(); // A lost break code could leave a key stuck down.
    frameBit = 0;
    return;
  }
  ++frameBit;
}

void ps2_keyboard_begin()
{
  ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
    EIMSK &= ~_BV(INT0);
    DDRD &= ~KeyboardPins;
    PORTD |= KeyboardPins;

    eventHead = eventTail = 0;
    eventOverrun = false;
    frameBit = 0;
    resetKeyState();

    EICRA = (EICRA & ~(_BV(ISC01) | _BV(ISC00))) | _BV(ISC01);
    EIFR = _BV(INTF0);
    EIMSK |= _BV(INT0);
  }
}

bool ps2_keyboard_key_down(uint16_t code)
{
  if (code >= KeyCodeCount) return false;
  return (heldKeys[code >> 3] & _BV(code & 7)) != 0;
}

bool ps2_keyboard_read(Ps2KeyEvent &event)
{
  uint16_t packed = 0;
  ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
    if (eventOverrun) {
      eventTail = eventHead;
      eventOverrun = false;
    } else if (eventTail != eventHead) {
      packed = eventQueue[eventTail];
      eventTail = (eventTail + 1) & EventMask;
    }
  }
  if (packed == 0) return false;

  event.code = packed & ~EventReleased;
  event.released = (packed & EventReleased) != 0;
  return true;
}
