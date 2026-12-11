/* Build an interactive MPC bytecode demo. The native program only assembles
   the image; all input handling, game logic and output run inside the VM.

   Registers 2..6 hold hull, energy, enemy, sector and kills. Registers 7/8
   are zero/one. The string, decimal and status routines have separate return
   registers because this instruction set has no CALL or stack instruction. */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>

enum {
    LD = 1, LDI = 3, ADD = 4, SUB = 5, JMPNZ = 6, JMPLT = 7,
    DIVMODU = 9, SHR = 13, OR = 16, INC = 18,
    SEROUT = 20, MOV = 21, SERIN = 22, SERAVAIL = 23
};

enum {
    COMMAND, AVAILABLE, HULL, ENERGY, ENEMY, SECTOR, KILLS, ZERO, ONE,
    TEMP, CONDITION, UNUSED, NUMBER, DIVISOR, DIGIT, REMAINDER, STARTED,
    WORK, OUTPUT, DECIMAL_RETURN, STATUS_RETURN, TARGET, STRING, STRING_RETURN
};

enum {
    RESET, PROMPT, POLL, READ_COMMAND, HELP_COMMAND, SCAN_COMMAND,
    FIRE_COMMAND, REPAIR_COMMAND, JUMP_COMMAND, QUIT_COMMAND, UNKNOWN_COMMAND,
    GAME_OVER, VICTORY, ALREADY_CLEAR, NO_FIRE_ENERGY, FULL_HULL,
    NO_REPAIR_ENERGY, REPAIR_CAPPED, JUMP_BLOCKED, JUMP_CAPPED,
    PRINT_STRING, PRINT_STRING_LOOP, PRINT_CHARACTER,
    PRINT_DECIMAL, DECIMAL_LOOP, DECIMAL_DIGIT, DECIMAL_NEXT, PRINT_STATUS,
    TEXT_INTRO, TEXT_HELP, TEXT_PROMPT, TEXT_NEWLINE, TEXT_HIT, TEXT_VICTORY,
    TEXT_CLEAR, TEXT_NO_FIRE, TEXT_FULL_HULL, TEXT_NO_REPAIR, TEXT_REPAIRED,
    TEXT_JUMP, TEXT_JUMP_BLOCKED, TEXT_GAME_OVER, TEXT_UNKNOWN, TEXT_QUIT,
    TEXT_SECTOR, TEXT_HULL, TEXT_ENERGY, TEXT_ENEMY, TEXT_KILLS,
    LABEL_COUNT
};

static uint8_t image[8192];
static unsigned image_size;
static unsigned addresses[1024];
static unsigned next_label = LABEL_COUNT;
static struct { unsigned offset; unsigned label; } fixups[512];
static unsigned fixup_count;

static void fail(const char *message)
{
    fprintf(stderr, "%s\n", message);
    exit(1);
}

static void byte(unsigned value)
{
    if(image_size >= sizeof(image)) fail("Demo exceeds external SRAM");
    image[image_size++] = (uint8_t)value;
}

static void op1(unsigned opcode, unsigned a)
{
    byte(opcode); byte(a);
}

static void op2(unsigned opcode, unsigned a, unsigned b)
{
    byte(opcode); byte(a); byte(b);
}

static void op3(unsigned opcode, unsigned a, unsigned b, unsigned c)
{
    byte(opcode); byte(a); byte(b); byte(c);
}

static void word(uint32_t value)
{
    byte(value >> 24); byte(value >> 16); byte(value >> 8); byte(value);
}

static void ldi(unsigned reg, uint32_t value)
{
    op1(LDI, reg); word(value);
}

static unsigned new_label(void)
{
    if(next_label >= sizeof(addresses) / sizeof(addresses[0])) fail("Too many labels");
    return next_label++;
}

static void label(unsigned id)
{
    if(addresses[id] != UINT32_MAX) fail("Duplicate label");
    addresses[id] = image_size;
}

static void ldi_label(unsigned reg, unsigned id)
{
    if(fixup_count >= sizeof(fixups) / sizeof(fixups[0])) fail("Too many label references");
    op1(LDI, reg);
    fixups[fixup_count].offset = image_size;
    fixups[fixup_count++].label = id;
    word(0);
}

static void jump(unsigned id)
{
    ldi_label(TARGET, id); op2(JMPNZ, ONE, TARGET);
}

static void branch_nz(unsigned reg, unsigned id)
{
    ldi_label(TARGET, id); op2(JMPNZ, reg, TARGET);
}

static void branch_zero(unsigned reg, unsigned id)
{
    unsigned skip = new_label();
    branch_nz(reg, skip); jump(id); label(skip);
}

static void branch_lt(unsigned a, unsigned b, unsigned id)
{
    ldi_label(TARGET, id); op3(JMPLT, a, b, TARGET);
}

static void branch_equal(unsigned reg, unsigned value, unsigned id)
{
    ldi(TEMP, value); op3(SUB, reg, TEMP, CONDITION); branch_zero(CONDITION, id);
}

static void print(unsigned text)
{
    unsigned back = new_label();
    ldi_label(STRING, text); ldi_label(STRING_RETURN, back);
    jump(PRINT_STRING); label(back);
}

static void decimal(unsigned reg)
{
    unsigned back = new_label();
    op2(MOV, NUMBER, reg); ldi_label(DECIMAL_RETURN, back);
    jump(PRINT_DECIMAL); label(back);
}

static void status(void)
{
    unsigned back = new_label();
    ldi_label(STATUS_RETURN, back); jump(PRINT_STATUS); label(back);
}

static void response(unsigned text)
{
    print(text); jump(PROMPT);
}

static void text(unsigned id, const char *value)
{
    label(id);
    while(*value) byte((uint8_t)*value++);
    byte(0);
}

static void build_program(void)
{
    unsigned i;
    for(i = 0; i < sizeof(addresses) / sizeof(addresses[0]); i++) addresses[i] = UINT32_MAX;

    ldi(ZERO, 0); ldi(ONE, 1);
    label(RESET);
    ldi(HULL, 100); ldi(ENERGY, 100); ldi(ENEMY, 60); ldi(SECTOR, 1); ldi(KILLS, 0);
    print(TEXT_INTRO); status();

    label(PROMPT);
    print(TEXT_PROMPT);
    label(POLL);
    op1(SERAVAIL, AVAILABLE);
    branch_nz(AVAILABLE, READ_COMMAND); jump(POLL);

    label(READ_COMMAND);
    op1(SERIN, COMMAND);
    /* Ignore control bytes and spaces, so all monitor line-ending modes work. */
    ldi(TEMP, 33); branch_lt(COMMAND, TEMP, POLL);
    ldi(TEMP, 32); op3(OR, COMMAND, TEMP, COMMAND); /* ASCII lowercase. */
    op1(SEROUT, COMMAND); print(TEXT_NEWLINE);
    branch_equal(COMMAND, 'q', QUIT_COMMAND);
    branch_equal(COMMAND, 'n', RESET);
    branch_equal(COMMAND, 'h', HELP_COMMAND);
    branch_equal(COMMAND, '?', HELP_COMMAND);
    branch_equal(COMMAND, 's', SCAN_COMMAND);
    branch_zero(HULL, GAME_OVER);
    branch_equal(COMMAND, 'f', FIRE_COMMAND);
    branch_equal(COMMAND, 'r', REPAIR_COMMAND);
    branch_equal(COMMAND, 'j', JUMP_COMMAND);
    jump(UNKNOWN_COMMAND);

    label(HELP_COMMAND); response(TEXT_HELP);
    label(SCAN_COMMAND); status(); jump(PROMPT);
    label(UNKNOWN_COMMAND); response(TEXT_UNKNOWN);

    label(FIRE_COMMAND);
    branch_zero(ENEMY, ALREADY_CLEAR);
    ldi(TEMP, 10); branch_lt(ENERGY, TEMP, NO_FIRE_ENERGY);
    op3(SUB, ENERGY, TEMP, ENERGY);
    ldi(TEMP, 20); op3(SUB, ENEMY, TEMP, ENEMY);
    branch_zero(ENEMY, VICTORY);
    ldi(TEMP, 10); op3(SUB, HULL, TEMP, HULL);
    branch_zero(HULL, GAME_OVER);
    print(TEXT_HIT); status(); jump(PROMPT);

    label(VICTORY);
    op1(INC, KILLS); print(TEXT_VICTORY); status(); jump(PROMPT);
    label(ALREADY_CLEAR); response(TEXT_CLEAR);
    label(NO_FIRE_ENERGY); response(TEXT_NO_FIRE);

    label(REPAIR_COMMAND);
    branch_equal(HULL, 100, FULL_HULL);
    ldi(TEMP, 15); branch_lt(ENERGY, TEMP, NO_REPAIR_ENERGY);
    op3(SUB, ENERGY, TEMP, ENERGY);
    ldi(TEMP, 20); op3(ADD, HULL, TEMP, HULL);
    ldi(TEMP, 100); branch_lt(HULL, TEMP, REPAIR_CAPPED); ldi(HULL, 100);
    label(REPAIR_CAPPED);
    print(TEXT_REPAIRED); status(); jump(PROMPT);
    label(FULL_HULL); response(TEXT_FULL_HULL);
    label(NO_REPAIR_ENERGY); response(TEXT_NO_REPAIR);

    label(JUMP_COMMAND);
    branch_nz(ENEMY, JUMP_BLOCKED);
    op1(INC, SECTOR); ldi(ENEMY, 60);
    ldi(TEMP, 30); op3(ADD, ENERGY, TEMP, ENERGY);
    ldi(TEMP, 100); branch_lt(ENERGY, TEMP, JUMP_CAPPED); ldi(ENERGY, 100);
    label(JUMP_CAPPED);
    print(TEXT_JUMP); status(); jump(PROMPT);
    label(JUMP_BLOCKED); response(TEXT_JUMP_BLOCKED);

    label(GAME_OVER); print(TEXT_GAME_OVER); status(); jump(PROMPT);
    label(QUIT_COMMAND); print(TEXT_QUIT); byte(0); /* HALT. */

    /* Print a NUL-terminated string. LD reads a big-endian word, so its high
       byte is the character at STRING. Nothing modifies program SRAM. */
    label(PRINT_STRING);
    ldi(WORK, 24);
    label(PRINT_STRING_LOOP);
    op2(LD, OUTPUT, STRING); op3(SHR, OUTPUT, WORK, OUTPUT);
    branch_nz(OUTPUT, PRINT_CHARACTER); op2(JMPNZ, ONE, STRING_RETURN);
    label(PRINT_CHARACTER);
    op1(SEROUT, OUTPUT); op1(INC, STRING); jump(PRINT_STRING_LOOP);

    /* Print an unsigned 32-bit number without leading zeroes. */
    label(PRINT_DECIMAL);
    ldi(DIVISOR, 1000000000U); ldi(STARTED, 0); ldi(TEMP, '0'); ldi(CONDITION, 10);
    label(DECIMAL_LOOP);
    op3(DIVMODU, NUMBER, DIVISOR, DIGIT); byte(REMAINDER);
    op2(MOV, NUMBER, REMAINDER);
    branch_nz(DIGIT, DECIMAL_DIGIT); branch_nz(STARTED, DECIMAL_DIGIT);
    op3(SUB, DIVISOR, ONE, WORK); branch_nz(WORK, DECIMAL_NEXT);
    label(DECIMAL_DIGIT);
    op3(ADD, DIGIT, TEMP, OUTPUT); op1(SEROUT, OUTPUT); ldi(STARTED, 1);
    label(DECIMAL_NEXT);
    op3(DIVMODU, DIVISOR, CONDITION, DIVISOR); byte(REMAINDER);
    branch_nz(DIVISOR, DECIMAL_LOOP); op2(JMPNZ, ONE, DECIMAL_RETURN);

    label(PRINT_STATUS);
    print(TEXT_SECTOR); decimal(SECTOR);
    print(TEXT_HULL); decimal(HULL);
    print(TEXT_ENERGY); decimal(ENERGY);
    print(TEXT_ENEMY); decimal(ENEMY);
    print(TEXT_KILLS); decimal(KILLS);
    print(TEXT_NEWLINE); op2(JMPNZ, ONE, STATUS_RETURN);

    text(TEXT_INTRO, "MPC STARSHIP\r\n   /\\\r\n <[==]>\r\n  /__\\\r\nSurvive as many sectors as you can. Press h for commands.\r\n");
    text(TEXT_HELP, "s scan | f fire | r repair | j jump | n new | h help | q quit\r\nFire: 10 energy, 20 damage. Return fire: 10 hull.\r\nRepair: 15 energy, +20 hull. Jump after a kill: +30 energy.\r\n");
    text(TEXT_PROMPT, "> "); text(TEXT_NEWLINE, "\r\n");
    text(TEXT_HIT, "Hit! Enemy returned fire.\r\n");
    text(TEXT_VICTORY, "Target destroyed! Sector clear.\r\n");
    text(TEXT_CLEAR, "Sector already clear. Jump with j.\r\n");
    text(TEXT_NO_FIRE, "Not enough energy to fire. Start a new mission with n.\r\n");
    text(TEXT_FULL_HULL, "Hull already at full strength.\r\n");
    text(TEXT_NO_REPAIR, "Not enough energy to repair.\r\n");
    text(TEXT_REPAIRED, "Repair complete.\r\n");
    text(TEXT_JUMP, "Jump complete. New hostile contact!\r\n");
    text(TEXT_JUMP_BLOCKED, "Clear this sector first.\r\n");
    text(TEXT_GAME_OVER, "GAME OVER. Press n for a new mission.\r\n");
    text(TEXT_UNKNOWN, "Unknown command. Press h for help.\r\n");
    text(TEXT_QUIT, "Mission ended.\r\n");
    text(TEXT_SECTOR, "Sector: "); text(TEXT_HULL, "  Hull: ");
    text(TEXT_ENERGY, "  Energy: "); text(TEXT_ENEMY, "  Enemy: "); text(TEXT_KILLS, "  Kills: ");

    for(i = 0; i < fixup_count; i++) {
        unsigned offset = fixups[i].offset;
        uint32_t address = addresses[fixups[i].label];
        if(address == UINT32_MAX) fail("Undefined label");
        image[offset] = (uint8_t)(address >> 24); image[offset + 1] = (uint8_t)(address >> 16);
        image[offset + 2] = (uint8_t)(address >> 8); image[offset + 3] = (uint8_t)address;
    }
}

int main(int argc, char **argv)
{
    const char *path = argc > 1 ? argv[1] : "serial_starship.bin";
    FILE *file;
    if(argc > 2) fail("Usage: build_serial_starship.exe [output.bin]");
    build_program();
    file = fopen(path, "wb");
    if(!file) { perror(path); return 1; }
    if(fwrite(image, 1, image_size, file) != image_size) fail("Could not write bytecode image");
    if(fclose(file)) fail("Could not close bytecode image");
    printf("Wrote %u bytes to %s\n", image_size, path);
    return 0;
}
