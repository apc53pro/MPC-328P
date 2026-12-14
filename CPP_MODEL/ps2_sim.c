#include "ps2_sim.h"

#include <windows.h>

/* One bit per Set 2 code, 512 codes, updated from the GUI thread and read by the VM. */
static volatile LONG held_keys[PS2_KEY_CODE_COUNT / 32];

void ps2_set_key(uint16_t code, int down)
{
    LONG mask;
    if (code >= PS2_KEY_CODE_COUNT) return;
    mask = (LONG)(1UL << (code & 31));
    if (down) InterlockedOr(&held_keys[code >> 5], mask);
    else InterlockedAnd(&held_keys[code >> 5], ~mask);
}

int ps2_key_down(uint16_t code)
{
    if (code >= PS2_KEY_CODE_COUNT) return 0;
    return (InterlockedCompareExchange(&held_keys[code >> 5], 0, 0) >> (code & 31)) & 1;
}

void ps2_release_all(void)
{
    unsigned i;
    for (i = 0; i < PS2_KEY_CODE_COUNT / 32; ++i) InterlockedExchange(&held_keys[i], 0);
}

unsigned ps2_held_count(void)
{
    unsigned i, count = 0;
    for (i = 0; i < PS2_KEY_CODE_COUNT / 32; ++i) {
        unsigned long bits = (unsigned long)InterlockedCompareExchange(&held_keys[i], 0, 0);
        while (bits) { bits &= bits - 1; ++count; }
    }
    return count;
}

/* Set 1 make code -> Set 2 make code, for 0x00..0x58. */
static const uint8_t set1_to_set2[0x59] = {
    0x00, 0x76, 0x16, 0x1E, 0x26, 0x25, 0x2E, 0x36, /* 00-07: -, Esc, 1..6 */
    0x3D, 0x3E, 0x46, 0x45, 0x4E, 0x55, 0x66, 0x0D, /* 08-0F: 7..0, -, =, Bksp, Tab */
    0x15, 0x1D, 0x24, 0x2D, 0x2C, 0x35, 0x3C, 0x43, /* 10-17: Q W E R T Y U I */
    0x44, 0x4D, 0x54, 0x5B, 0x5A, 0x14, 0x1C, 0x1B, /* 18-1F: O P [ ] Enter LCtrl A S */
    0x23, 0x2B, 0x34, 0x33, 0x3B, 0x42, 0x4B, 0x4C, /* 20-27: D F G H J K L ; */
    0x52, 0x0E, 0x12, 0x5D, 0x1A, 0x22, 0x21, 0x2A, /* 28-2F: ' ` LShift \ Z X C V */
    0x32, 0x31, 0x3A, 0x41, 0x49, 0x4A, 0x59, 0x7C, /* 30-37: B N M , . / RShift KP* */
    0x11, 0x29, 0x58, 0x05, 0x06, 0x04, 0x0C, 0x03, /* 38-3F: LAlt Space Caps F1..F5 */
    0x0B, 0x83, 0x0A, 0x01, 0x09, 0x77, 0x7E, 0x6C, /* 40-47: F6..F10 NumLk ScrLk KP7 */
    0x75, 0x7D, 0x7B, 0x6B, 0x73, 0x74, 0x79, 0x69, /* 48-4F: KP8 KP9 KP- KP4 KP5 KP6 KP+ KP1 */
    0x72, 0x7A, 0x70, 0x71, 0x00, 0x00, 0x61, 0x78, /* 50-57: KP2 KP3 KP0 KP. - - ISO\ F11 */
    0x07                                            /* 58: F12 */
};

uint16_t ps2_from_windows_scan(unsigned scan_code, int extended)
{
    if (extended) {
        switch (scan_code) {
            case 0x45: return 0x77;                     /* Num Lock: Windows flags it extended. */
            case 0x5B: return PS2_KEY_EXTENDED | 0x1F;  /* Left Windows */
            case 0x5C: return PS2_KEY_EXTENDED | 0x27;  /* Right Windows */
            case 0x5D: return PS2_KEY_EXTENDED | 0x2F;  /* Menu */
            case 0x2A: case 0x36: return 0;             /* Fake shifts, ignored by PS2_KB.cpp */
        }
        if (scan_code < sizeof(set1_to_set2) && set1_to_set2[scan_code])
            return (uint16_t)(PS2_KEY_EXTENDED | set1_to_set2[scan_code]);
        return 0;
    }
    if (scan_code == 0x73) return 0x51;  /* ABNT2 / ? */
    if (scan_code == 0x7E) return 0x6D;  /* ABNT2 keypad . */
    if (scan_code == 0x45) return 0;  /* Pause: the firmware never reports it as held. */
    if (scan_code < sizeof(set1_to_set2)) return set1_to_set2[scan_code];
    return 0;
}

uint16_t ps2_abnt2_key(char character, int *shifted)
{
    static const char plain[]  = "1234567890-=qwertyuiop[asdfghjkl~]zxcvbnm,.;/\\' \n\b\t\x1B";
    static const char shift[]  = "!@#$%\x01&*()_+QWERTYUIOP{ASDFGHJKL^}ZXCVBNM<>:?|\"";
    static const uint8_t codes[] = {
        0x16, 0x1E, 0x26, 0x25, 0x2E, 0x36, 0x3D, 0x3E, 0x46, 0x45, 0x4E, 0x55, /* 1..0 - = */
        0x15, 0x1D, 0x24, 0x2D, 0x2C, 0x35, 0x3C, 0x43, 0x44, 0x4D, 0x5B,       /* Q..P [ */
        0x1C, 0x1B, 0x23, 0x2B, 0x34, 0x33, 0x3B, 0x42, 0x4B, 0x52, 0x5D,       /* A..L ~ ] */
        0x1A, 0x22, 0x21, 0x2A, 0x32, 0x31, 0x3A, 0x41, 0x49, 0x4A, 0x51,       /* Z..M , . ; / */
        0x61, 0x0E, 0x29, 0x5A, 0x66, 0x0D, 0x76                                /* \ ' space Enter Bksp Tab Esc */
    };
    size_t i;
    if (character <= 1) return 0;
    for (i = 0; i < sizeof(codes); ++i) {
        if (plain[i] == character) { *shifted = 0; return codes[i]; }
        if (i < sizeof(shift) - 1 && shift[i] == character) { *shifted = 1; return codes[i]; }
    }
    return 0;
}
