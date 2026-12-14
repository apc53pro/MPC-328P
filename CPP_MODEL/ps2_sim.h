#ifndef MPC328P_PS2_SIM_H
#define MPC328P_PS2_SIM_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Codes match the firmware's PS2_KB.h: Scan Code Set 2, bit 8 set for E0 keys. */
#define PS2_KEY_EXTENDED 0x0100u
#define PS2_KEY_CODE_COUNT (2u * PS2_KEY_EXTENDED)

/* Thread-safe held-key table, like the firmware's heldKeys[]. */
void ps2_set_key(uint16_t code, int down);
int ps2_key_down(uint16_t code);    /* ps2_keyboard_key_down(): 0 for codes >= 512. */
void ps2_release_all(void);         /* Like a receive error or keyboard reset. */
unsigned ps2_held_count(void);

/* Windows reports Scan Code Set 1 in WM_KEYDOWN's lParam. Returns the Set 2
   code, or 0 for keys the firmware never reports as held (such as Pause). */
uint16_t ps2_from_windows_scan(unsigned scan_code, int extended);

/* Key that types an ASCII character on an ABNT2 keyboard, and whether Shift is
   held. '\n', '\b', '\t' and Escape are keys too. Returns 0 if there is none. */
uint16_t ps2_abnt2_key(char character, int *shifted);

#ifdef __cplusplus
}
#endif
#endif
