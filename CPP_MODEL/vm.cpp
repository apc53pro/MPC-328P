#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <windows.h>
#include "vm_support.h"
#include "ps2_sim.h"

/*
Model of MPC-328P_Firmware.ino: setup() probes two 23K256 SPI SRAMs and
loop() rewrites prog[] to SRAM and runs the VM, again after every HALT.

The convention this VM will follow is that register CACHE_BASE will
hold the base address of the program instruction block that is
currently loaded into the cache so that cache misses can be
identified
*/
enum { INSTR_CACHE_SIZE = 256 };

enum { REGS_SIZE = VM_REGS_SIZE };
uint32_t REGS[REGS_SIZE];

uint8_t INSTR_CACHE[INSTR_CACHE_SIZE];

/* The two external SPI SRAM chips. Each ignores address bit 15. */
static uint8_t SRAM_CHIP[VM_SRAM_CHIP_COUNT][VM_SRAM_CHIP_SIZE];
uint32_t SRAM_00_SIZE = 0;
uint32_t SRAM_01_SIZE = 0;

/* The program the firmware keeps in flash as prog[]. */
static uint8_t PROG[VM_SRAM_SIZE];
static size_t PROG_SIZE = 0;

uint32_t PC = 0;
uint8_t SP_REG = 22;
uint8_t FP_REG = 23;
uint32_t CACHE_BASE = 0;

/* millis() counts from power-on; setup() spends 2000 ms in delay(). */
static LARGE_INTEGER BOOT_TIME, COUNTER_FREQUENCY;
enum { SETUP_DELAY_MS = 2000 };

int vm_set_program(const uint8_t *bytes, size_t size)
{
    if(size > VM_SRAM_SIZE) return 0;
    memcpy(PROG, bytes, size);
    PROG_SIZE = size;
    return 1;
}

static void writeByte_raw(uint32_t address, uint8_t data, uint8_t chip)
{
    SRAM_CHIP[chip][address & (VM_SRAM_CHIP_SIZE - 1)] = data;
}

static uint8_t readByte_raw(uint32_t address, uint8_t chip)
{
    return SRAM_CHIP[chip][address & (VM_SRAM_CHIP_SIZE - 1)];
}

static void writeByte(uint32_t address, uint8_t data)
{
    if(address >= SRAM_00_SIZE + SRAM_01_SIZE) return;
    if(address < SRAM_00_SIZE) writeByte_raw(address, data, 0);
    else writeByte_raw(address - SRAM_00_SIZE, data, 1);
}

static uint8_t readByte(uint32_t address)
{
    if(address >= SRAM_00_SIZE + SRAM_01_SIZE) return 0;
    if(address < SRAM_00_SIZE) return readByte_raw(address, 0);
    return readByte_raw(address - SRAM_00_SIZE, 1);
}

uint8_t vm_read_sram(uint32_t address)
{
    return readByte(address);
}

/* Same probe as the firmware, including the bytes it leaves behind. */
static uint32_t test_SRAM_size(uint8_t chip)
{
    uint8_t zeroByte = 0xAA;
    writeByte_raw(0, zeroByte, chip);
    if(readByte_raw(0, chip) == zeroByte)
    {
        uint32_t addr = 16;
        uint8_t testByte = 0x55;
        uint8_t read = 0;
        while(read != testByte && addr < 65536UL)
        {
            addr = addr * 2;
            writeByte_raw(addr, testByte, chip);
            read = readByte_raw(0, chip);
        }
        if(read == testByte) return addr;
    }
    return 0;
}

static uint32_t millis(void)
{
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    return (uint32_t)((uint64_t)(now.QuadPart - BOOT_TIME.QuadPart) * 1000 /
                      (uint64_t)COUNTER_FREQUENCY.QuadPart) + SETUP_DELAY_MS;
}

/* AVR libgcc __udivmodsi4: dividing by zero gives 0xFFFFFFFF, remainder = dividend. */
static void avr_divmodu(uint32_t dividend, uint32_t divisor, uint32_t *quotient, uint32_t *remainder)
{
    if(divisor == 0)
    {
        *quotient = 0xFFFFFFFFu;
        *remainder = dividend;
        return;
    }
    *quotient = dividend / divisor;
    *remainder = dividend % divisor;
}

/* AVR libgcc __divmodsi4: unsigned division of magnitudes, then the signs. */
static void avr_divmods(uint32_t dividend, uint32_t divisor, uint32_t *quotient, uint32_t *remainder)
{
    int dividend_negative = (int32_t)dividend < 0, divisor_negative = (int32_t)divisor < 0;
    uint32_t q, r;
    avr_divmodu(dividend_negative ? 0u - dividend : dividend,
                divisor_negative ? 0u - divisor : divisor, &q, &r);
    *quotient = dividend_negative != divisor_negative ? 0u - q : q;
    *remainder = dividend_negative ? 0u - r : r;
}

/* avr-gcc shifts by the count's low byte in a dec/brpl loop: 129..255 shift 0 times. */
static unsigned avr_shift_count(uint32_t count)
{
    unsigned low = count & 0xFF;
    return low <= 128 ? low : 0;
}

static uint32_t avr_shl(uint32_t value, uint32_t count)
{
    unsigned n = avr_shift_count(count);
    return n >= 32 ? 0 : value << n;
}

static uint32_t avr_shr(uint32_t value, uint32_t count)
{
    unsigned n = avr_shift_count(count);
    return n >= 32 ? 0 : value >> n;
}

static uint32_t avr_sar(uint32_t value, uint32_t count)
{
    unsigned n = avr_shift_count(count);
    if(n >= 32) return (int32_t)value < 0 ? 0xFFFFFFFFu : 0;
    return (uint32_t)((int32_t)value >> n);
}

void UPD_CACHE()
{
    PC = 0;

    for(uint16_t i = 0; i < INSTR_CACHE_SIZE; i++)
    {
        INSTR_CACHE[i] = readByte(CACHE_BASE + i);
    }
}

void INC_PC()
{
    PC++;

    if(PC >= INSTR_CACHE_SIZE)
    {
        CACHE_BASE += INSTR_CACHE_SIZE;
        UPD_CACHE();
    }
}

uint8_t FETCH_BYTE()
{
    INC_PC();
    return INSTR_CACHE[PC];
}

/* Closing the monitor must also stop programs that never access serial. */
static int VM_CHECK_STATE(vm_context *context)
{
    if(InterlockedCompareExchange(&context->stop_requested, 0, 0))
    {
        context->result = VM_STOPPED;
        return 1;
    }
    if(context->max_instructions && context->instructions >= context->max_instructions)
    {
        context->result = VM_INSTRUCTION_LIMIT;
        return 1;
    }
    while(context->next_key_event < context->key_event_count &&
          context->key_events[context->next_key_event].at <= context->instructions)
    {
        const vm_key_event *event = &context->key_events[context->next_key_event++];
        ps2_set_key(event->code, event->down);
    }
    context->instructions++;
    return 0;
}

/* --type-file: a program that scans the keyboard queries Enter once per scan.
   Change one key every two scans, so each state is seen, however long the
   program spends between scans. */
static void VM_TYPE_KEY(vm_context *context, uint16_t code)
{
    if(code != 0x5A || context->next_typed_key >= context->typed_key_count) return;
    if(++context->key_scans & 1) return;
    const vm_key_event *event = &context->typed_keys[context->next_typed_key++];
    ps2_set_key(event->code, event->down);
}

static int invalid_opcode(vm_context *context, uint8_t opcode)
{
    /* The firmware jumps through a table entry past its end here. */
    snprintf(context->error, sizeof(context->error), "Invalid opcode %u at address %lu",
             (unsigned)opcode, (unsigned long)(CACHE_BASE + PC));
    context->result = VM_ERROR;
    return VM_ERROR;
}

#define VM_CHECK() do { if(VM_CHECK_STATE(context)) return context->result; } while(0)
#define DISPATCH(opcode_expression) do { \
        uint8_t opcode_ = (opcode_expression); \
        if(opcode_ >= OPCODE_COUNT) return invalid_opcode(context, opcode_); \
        goto *instr_dispatch[opcode_]; \
    } while(0)
#define NEXT() do { VM_CHECK(); DISPATCH(FETCH_BYTE()); } while(0)

static int execute_vm(vm_context *context)
{
    CACHE_BASE = 0;
    static void *instr_dispatch[OPCODE_COUNT] =
    {
        &&HALT,
        &&LD,
        &&ST,
        &&LDI,
        &&ADD,
        &&SUB,
        &&JMPNZ,
        &&JMPLT,
        &&MUL,
        &&DIVMODU,
        &&DIVMODS,
        &&JMPLTS,
        &&SHL,
        &&SHR,
        &&SAR,
        &&AND,
        &&OR,
        &&XOR,
        &&INC,
        &&DECR,
        &&SEROUT,
        &&MOV,
        &&SERIN,
        &&SERAVAIL,
        &&KBHDN,
        &&MILLIS,
        &&CALL,
        &&RET,
        &&PUSH,
        &&POP,
        &&ENTER,
        &&LEAVE
    };

    UPD_CACHE();
    VM_CHECK();
    DISPATCH(INSTR_CACHE[PC]);

    HALT:
    {
        for(int i = 0; i < REGS_SIZE; i++)
        {
            fprintf(stderr, "\nREG %d = %lu", i, (unsigned long)REGS[i]);
        }

        fprintf(stderr, "\nHALTED\n");
        context->result = VM_HALTED;
        return VM_HALTED;
    }

    /*LOAD INDIRECT
    1 byte opcode, 1 byte target register, 1 byte register
    holding the address
    */
    LD:
    {
        uint8_t t_reg = FETCH_BYTE();

        uint8_t a_reg = FETCH_BYTE();
        uint32_t full_word = ((uint32_t)(readByte(REGS[a_reg])) << 24) | ((uint32_t)(readByte(REGS[a_reg] + 1)) << 16) | ((uint32_t)(readByte(REGS[a_reg] + 2)) << 8) | ((uint32_t)(readByte(REGS[a_reg] + 3)));
        REGS[t_reg] = full_word;

        NEXT();
    }

    /*STORE INDIRECT
    1 byte opcode, 1 byte target register, 1 byte register
    holding the address
    */
    ST:
    {
        uint8_t t_reg = FETCH_BYTE();

        uint8_t a_reg = FETCH_BYTE();
        writeByte(REGS[a_reg], REGS[t_reg]>>24);
        writeByte(REGS[a_reg] + 1, REGS[t_reg]>>16);
        writeByte(REGS[a_reg] + 2, REGS[t_reg]>>8);
        writeByte(REGS[a_reg] + 3, REGS[t_reg]);

        NEXT();
    }

    /*LOAD IMMEDIATE
    1 byte opcode, 1 byte target register, 4 bytes immediate
    holding the address
    */
    LDI:
    {
        uint8_t t_reg = FETCH_BYTE();

        uint32_t immediate = 0;
        immediate = immediate | ((uint32_t)FETCH_BYTE() << 24);
        immediate = immediate | ((uint32_t)FETCH_BYTE() << 16);
        immediate = immediate | ((uint32_t)FETCH_BYTE() << 8);
        immediate = immediate | ((uint32_t)FETCH_BYTE());

        REGS[t_reg] = immediate;

        NEXT();
    }

    /*ADD
    1 byte opcode, 1 byte register 1, 1 byte register 2, 1 byte store register
    */
    ADD:
    {
        uint8_t reg_0 = FETCH_BYTE();
        uint8_t reg_1 = FETCH_BYTE();
        uint8_t t_reg = FETCH_BYTE();

        REGS[t_reg] = REGS[reg_0] + REGS[reg_1];

        NEXT();
    }

    /*SUB
    1 byte opcode, 1 byte register 1, 1 byte register 2, 1 byte store register
    */
    SUB:
    {
        uint8_t reg_0 = FETCH_BYTE();
        uint8_t reg_1 = FETCH_BYTE();
        uint8_t t_reg = FETCH_BYTE();

        REGS[t_reg] = REGS[reg_0] - REGS[reg_1];

        NEXT();
    }

    JMPNZ:
    {
        uint8_t reg_0 = FETCH_BYTE();
        uint8_t a_reg = FETCH_BYTE();

        if(REGS[reg_0] == 0)
        {
            NEXT();
        }

        if(REGS[a_reg] >= CACHE_BASE + INSTR_CACHE_SIZE || REGS[a_reg] < CACHE_BASE)
        {
            CACHE_BASE = REGS[a_reg];
            UPD_CACHE();
        }else
        {
            PC = REGS[a_reg] - CACHE_BASE;
        }

        VM_CHECK();
        DISPATCH(INSTR_CACHE[PC]);
    }

    /*JMPLT - IS REGISTER 0 LESS THAN REGISTER 1? IF SO, JUMP.
    1 byte opcode, 1 byte register 1, 1 byte register 2, 1 byte address register
    */
    JMPLT:
    {
        uint8_t reg_0 = FETCH_BYTE();
        uint8_t reg_1 = FETCH_BYTE();
        uint8_t a_reg = FETCH_BYTE();

        if(REGS[reg_0] >= REGS[reg_1])
        {
            NEXT();
        }

        if(REGS[a_reg] >= CACHE_BASE + INSTR_CACHE_SIZE || REGS[a_reg] < CACHE_BASE)
        {
            CACHE_BASE = REGS[a_reg];
            UPD_CACHE();
        }else
        {
            PC = REGS[a_reg] - CACHE_BASE;
        }

        VM_CHECK();
        DISPATCH(INSTR_CACHE[PC]);
    }

    MUL:
    {
        uint8_t reg_0 = FETCH_BYTE();
        uint8_t reg_1 = FETCH_BYTE();
        uint8_t t_reg = FETCH_BYTE();

        REGS[t_reg] = REGS[reg_0] * REGS[reg_1];

        NEXT();
    }

    DIVMODU:
    {
        uint8_t reg_0 = FETCH_BYTE();
        uint8_t reg_1 = FETCH_BYTE();
        uint8_t t_reg_div = FETCH_BYTE();
        uint8_t t_reg_mod = FETCH_BYTE();
        uint32_t quotient, remainder;

        avr_divmodu(REGS[reg_0], REGS[reg_1], &quotient, &remainder);
        REGS[t_reg_div] = quotient;
        REGS[t_reg_mod] = remainder;

        NEXT();
    }

    DIVMODS:
    {
        uint8_t reg_0 = FETCH_BYTE();
        uint8_t reg_1 = FETCH_BYTE();
        uint8_t t_reg_div = FETCH_BYTE();
        uint8_t t_reg_mod = FETCH_BYTE();
        uint32_t quotient, remainder;

        avr_divmods(REGS[reg_0], REGS[reg_1], &quotient, &remainder);
        REGS[t_reg_div] = quotient;
        REGS[t_reg_mod] = remainder;

        NEXT();
    }

    JMPLTS:
    {
        uint8_t reg_0 = FETCH_BYTE();
        uint8_t reg_1 = FETCH_BYTE();
        uint8_t a_reg = FETCH_BYTE();

        int32_t a  = (int32_t)REGS[reg_0];
        int32_t b  = (int32_t)REGS[reg_1];

        if(a >= b)
        {
            NEXT();
        }

        if(REGS[a_reg] >= CACHE_BASE + INSTR_CACHE_SIZE || REGS[a_reg] < CACHE_BASE)
        {
            CACHE_BASE = REGS[a_reg];
            UPD_CACHE();
        }else
        {
            PC = REGS[a_reg] - CACHE_BASE;
        }

        VM_CHECK();
        DISPATCH(INSTR_CACHE[PC]);
    }

    SHR:
    {
        uint8_t reg_0 = FETCH_BYTE();
        uint8_t reg_1 = FETCH_BYTE();
        uint8_t t_reg = FETCH_BYTE();

        REGS[t_reg] = avr_shr(REGS[reg_0], REGS[reg_1]);

        NEXT();
    }

    SHL:
    {
        uint8_t reg_0 = FETCH_BYTE();
        uint8_t reg_1 = FETCH_BYTE();
        uint8_t t_reg = FETCH_BYTE();

        REGS[t_reg] = avr_shl(REGS[reg_0], REGS[reg_1]);

        NEXT();
    }

    SAR:
    {
        uint8_t reg_0 = FETCH_BYTE();
        uint8_t reg_1 = FETCH_BYTE();
        uint8_t t_reg = FETCH_BYTE();

        REGS[t_reg] = avr_sar(REGS[reg_0], REGS[reg_1]);

        NEXT();
    }

    AND:
    {
        uint8_t reg_0 = FETCH_BYTE();
        uint8_t reg_1 = FETCH_BYTE();
        uint8_t t_reg = FETCH_BYTE();

        REGS[t_reg] = REGS[reg_0] & REGS[reg_1];

        NEXT();
    }

    OR:
    {
        uint8_t reg_0 = FETCH_BYTE();
        uint8_t reg_1 = FETCH_BYTE();
        uint8_t t_reg = FETCH_BYTE();

        REGS[t_reg] = REGS[reg_0] | REGS[reg_1];

        NEXT();
    }

    XOR:
    {
        uint8_t reg_0 = FETCH_BYTE();
        uint8_t reg_1 = FETCH_BYTE();
        uint8_t t_reg = FETCH_BYTE();

        REGS[t_reg] = REGS[reg_0] ^ REGS[reg_1];

        NEXT();
    }

    INC:
    {
        uint8_t reg_0 = FETCH_BYTE();

        REGS[reg_0] = REGS[reg_0] + 1;

        NEXT();
    }

    DECR:
    {
        uint8_t reg_0 = FETCH_BYTE();

        REGS[reg_0] = REGS[reg_0] - 1;

        NEXT();
    }

    SEROUT:
    {
        uint8_t reg_0 = FETCH_BYTE();

        // Send the low byte, without formatting, as Serial.write() does.
        // The UART thread drains TX; a full TX ring can stall only this VM thread.
        if(!serial_write(context->serial, (uint8_t)REGS[reg_0]))
        {
            context->result = VM_STOPPED;
            return VM_STOPPED;
        }

        NEXT();
    }

    MOV:
    {
        uint8_t reg_0 = FETCH_BYTE();
        uint8_t reg_1 = FETCH_BYTE();

        REGS[reg_0] = REGS[reg_1];

        NEXT();
    }

    SERIN:
    {
        uint8_t t_reg = FETCH_BYTE();
        // Preserve Arduino read()'s -1, distinct from the valid byte 0xFF.
        REGS[t_reg] = (uint32_t)serial_read(context->serial);
        NEXT();
    }

    SERAVAIL:
    {
        uint8_t t_reg = FETCH_BYTE();

        REGS[t_reg] = (uint32_t)serial_available(context->serial);

        NEXT();
    }

    //keyboard held down
    KBHDN:
    {
        uint8_t t_reg = FETCH_BYTE();
        uint8_t code_reg = FETCH_BYTE();

        VM_TYPE_KEY(context, (uint16_t)REGS[code_reg]);
        // ps2_keyboard_key_down() takes a uint16_t, so the register is truncated.
        REGS[t_reg] = (uint32_t)ps2_key_down((uint16_t)REGS[code_reg]);

        NEXT();
    }

    MILLIS:
    {
        uint8_t t_reg = FETCH_BYTE();

        REGS[t_reg] = millis();

        NEXT();
    }

    CALL:
    {
        uint8_t a_reg = FETCH_BYTE();

        uint32_t ret_addr = CACHE_BASE + PC + 1;

        REGS[SP_REG] = REGS[SP_REG] - 4;
        writeByte(REGS[SP_REG], ret_addr>>24);
        writeByte(REGS[SP_REG] + 1, ret_addr>>16);
        writeByte(REGS[SP_REG] + 2, ret_addr>>8);
        writeByte(REGS[SP_REG] + 3, ret_addr);

        if(REGS[a_reg] >= CACHE_BASE + INSTR_CACHE_SIZE || REGS[a_reg] < CACHE_BASE)
        {
            CACHE_BASE = REGS[a_reg];
            UPD_CACHE();
        }else
        {
            PC = REGS[a_reg] - CACHE_BASE;
        }

        VM_CHECK();
        DISPATCH(INSTR_CACHE[PC]);
    }

    RET:
    {
        uint32_t full_word = ((uint32_t)(readByte(REGS[SP_REG])) << 24) | ((uint32_t)(readByte(REGS[SP_REG] + 1)) << 16) | ((uint32_t)(readByte(REGS[SP_REG] + 2)) << 8) | ((uint32_t)(readByte(REGS[SP_REG] + 3)));

        REGS[SP_REG] = REGS[SP_REG] + 4;

        if(full_word >= CACHE_BASE + INSTR_CACHE_SIZE || full_word < CACHE_BASE)
        {
            CACHE_BASE = full_word;
            UPD_CACHE();
        }else
        {
            PC = full_word - CACHE_BASE;
        }

        VM_CHECK();
        DISPATCH(INSTR_CACHE[PC]);
    }

    PUSH:
    {
        uint8_t t_reg = FETCH_BYTE();

        REGS[SP_REG] = REGS[SP_REG] - 4;
        writeByte(REGS[SP_REG], REGS[t_reg]>>24);
        writeByte(REGS[SP_REG] + 1, REGS[t_reg]>>16);
        writeByte(REGS[SP_REG] + 2, REGS[t_reg]>>8);
        writeByte(REGS[SP_REG] + 3, REGS[t_reg]);

        NEXT();
    }

    POP:
    {
        uint8_t t_reg = FETCH_BYTE();
        uint32_t full_word = ((uint32_t)(readByte(REGS[SP_REG])) << 24) | ((uint32_t)(readByte(REGS[SP_REG] + 1)) << 16) | ((uint32_t)(readByte(REGS[SP_REG] + 2)) << 8) | ((uint32_t)(readByte(REGS[SP_REG] + 3)));

        REGS[t_reg] = full_word;
        REGS[SP_REG] = REGS[SP_REG] + 4;

        NEXT();
    }

    ENTER:
    {
        uint8_t size_reg = FETCH_BYTE();

        REGS[SP_REG] = REGS[SP_REG] - 4;
        writeByte(REGS[SP_REG], REGS[FP_REG]>>24);
        writeByte(REGS[SP_REG] + 1, REGS[FP_REG]>>16);
        writeByte(REGS[SP_REG] + 2, REGS[FP_REG]>>8);
        writeByte(REGS[SP_REG] + 3, REGS[FP_REG]);

        REGS[FP_REG] = REGS[SP_REG];
        REGS[SP_REG] = REGS[SP_REG] - REGS[size_reg];

        NEXT();
    }

    LEAVE:
    {
        REGS[SP_REG] = REGS[FP_REG];
        uint32_t full_word = ((uint32_t)(readByte(REGS[SP_REG])) << 24) | ((uint32_t)(readByte(REGS[SP_REG] + 1)) << 16) | ((uint32_t)(readByte(REGS[SP_REG] + 2)) << 8) | ((uint32_t)(readByte(REGS[SP_REG] + 3)));
        REGS[FP_REG] = full_word;
        REGS[SP_REG] = REGS[SP_REG] + 4;

        NEXT();
    }
}

static int serial_print(vm_context *context, const char *text)
{
    for(; *text; ++text)
        if(!serial_write(context->serial, (uint8_t)*text)) return 0;
    return 1;
}

static int serial_print_number(vm_context *context, uint32_t value)
{
    char text[16];
    snprintf(text, sizeof(text), "%lu", (unsigned long)value);
    return serial_print(context, text);
}

static int setup(vm_context *context)
{
    memset(REGS, 0, sizeof(REGS));
    memset(SRAM_CHIP, 0, sizeof(SRAM_CHIP));
    QueryPerformanceFrequency(&COUNTER_FREQUENCY);
    QueryPerformanceCounter(&BOOT_TIME);

    if(!serial_print(context, "\n--------TESTING SPI SRAM 0 ") ||
       !serial_print(context, "--------")) return 0;
    SRAM_00_SIZE = test_SRAM_size(0);
    if(!serial_print(context, "\n--------SRAM 0 SIZE: ") ||
       !serial_print_number(context, SRAM_00_SIZE) ||
       !serial_print(context, "--------")) return 0;

    if(!serial_print(context, "\n--------TESTING SPI SRAM 1") ||
       !serial_print(context, "--------")) return 0;
    SRAM_01_SIZE = test_SRAM_size(1);
    if(!serial_print(context, "\n--------SRAM 1 SIZE: ") ||
       !serial_print_number(context, SRAM_01_SIZE) ||
       !serial_print(context, "--------")) return 0;
    return 1;
}

int vm_run_board(vm_context *context)
{
    context->instructions = 0;
    context->next_key_event = 0;
    context->next_typed_key = 0;
    context->key_scans = 0;
    InterlockedExchange(&context->halts, 0);
    if(!setup(context)) return context->result = VM_STOPPED;

    for(;;)  /* loop() */
    {
        if(!serial_print(context, "\nSTARTING VM\n")) return context->result = VM_STOPPED;
        PC = 0;
        for(size_t i = 0; i < PROG_SIZE; i++)
        {
            writeByte((uint32_t)i, PROG[i]);
        }
        if(execute_vm(context) != VM_HALTED) return context->result;
        if(!serial_print(context, "\nHALTED\n")) return context->result = VM_STOPPED;
        InterlockedIncrement(&context->halts);
        if(context->stop_after_halts &&
           (uint64_t)InterlockedCompareExchange(&context->halts, 0, 0) >= context->stop_after_halts)
            return context->result = VM_HALTED;
    }
}
