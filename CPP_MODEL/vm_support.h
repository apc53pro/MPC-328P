#ifndef MPC328P_VM_SUPPORT_H
#define MPC328P_VM_SUPPORT_H

#include <stdint.h>
#include <windows.h>
#include "serial_sim.h"

enum {
    VM_REGS_SIZE = 24,
    /* Two 23K256 SPI SRAMs: chip 0 on CS pin 7, chip 1 on CS pin 8. */
    VM_SRAM_CHIP_SIZE = 32768,
    VM_SRAM_CHIP_COUNT = 2,
    VM_SRAM_SIZE = VM_SRAM_CHIP_SIZE * VM_SRAM_CHIP_COUNT,
    OPCODE_SEROUT = 20,
    OPCODE_MOV = 21,
    OPCODE_SERIN = 22,
    OPCODE_SERAVAIL = 23,
    OPCODE_KBHDN = 24,
    OPCODE_MILLIS = 25,
    OPCODE_CALL = 26,
    OPCODE_RET = 27,
    OPCODE_PUSH = 28,
    OPCODE_POP = 29,
    OPCODE_ENTER = 30,
    OPCODE_LEAVE = 31,
    OPCODE_COUNT = 32
};

enum {
    VM_HALTED,
    VM_ERROR,
    VM_STOPPED,
    VM_INSTRUCTION_LIMIT
};

/* A PS/2 key press or release applied when the instruction count reaches `at`. */
typedef struct vm_key_event {
    uint64_t at;
    uint16_t code;
    uint8_t down;
} vm_key_event;

typedef struct vm_context {
    SERIAL_SIM *serial;
    volatile LONG stop_requested;
    volatile LONG done;
    volatile LONG halts;          /* HALTs so far; the board restarts the VM after each. */
    uint64_t max_instructions;    /* Total across restarts; 0 means unlimited. */
    uint64_t instructions;
    uint64_t stop_after_halts;    /* 0: restart forever, like loop() on the board. */
    const vm_key_event *key_events;
    size_t key_event_count;
    size_t next_key_event;
    const vm_key_event *typed_keys;   /* Applied as the program scans the keyboard; `at` is unused. */
    size_t typed_key_count;
    size_t next_typed_key;
    uint64_t key_scans;
    int result;
    char error[256];
} vm_context;

extern uint32_t REGS[VM_REGS_SIZE];
extern uint32_t SRAM_00_SIZE, SRAM_01_SIZE;

/* The firmware's prog[] image, written to SRAM at every VM start. */
int vm_set_program(const uint8_t *bytes, size_t size);
/* Runs the firmware's setup() once, then loop() until a stop, error or limit. */
int vm_run_board(vm_context *context);
/* Byte at a VM address, as the firmware's readByte() returns it. */
uint8_t vm_read_sram(uint32_t address);

#endif
