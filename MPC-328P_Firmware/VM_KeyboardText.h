#ifndef MPC_328P_VM_KEYBOARD_TEXT_H
#define MPC_328P_VM_KEYBOARD_TEXT_H

#include <stdint.h>

// Read and echo a line, storing its trailing NUL within capacity.
uint16_t vm_keyboard_read_line(uint8_t *buffer, uint16_t capacity);

#endif
