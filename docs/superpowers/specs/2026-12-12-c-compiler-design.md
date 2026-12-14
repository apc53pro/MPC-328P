# On-board C compiler for the MPC-328P

Status: approved 2026-12-12, on the condition that the ISA is left alone. "Decided" marks the owner's choices.

## Intent

Make the MPC-328P a computer you can program on its own: type a C program on the PS/2 keyboard, run it, fix it, run it again. The compiler runs on the machine and produces programs for the machine. No PC compiler is involved.

This is taken to be the purpose of the new `CALL`, `RET`, `PUSH`, `POP`, `ENTER` and `LEAVE` instructions.

## Goals

- Enter, list, edit and run C programs at a prompt, using only the PS/2 keyboard. Output goes to the serial port.
- Report the first compile error with the line number the user typed.
- Return to the prompt after a program ends or is stopped, with the source intact.
- Run the same compiler image in the desktop model and on the board.

## Non-goals

- Compiling the compiler's own source.
- Loading source over serial, or saving it. SRAM is lost at power-off. `list` prints the program, so it can be copied from the serial window as a backup.
- A full-screen editor.
- Protecting the machine from bad pointers or stack overflow.

It has failed, even if it compiles C, if typing drops characters, or if an ordinary mistake in a program loses the source.

## Constraints

**Decided: the ISA does not change.** No new opcodes, and no change to the encoding or behavior of opcodes 0 to 31. The compiler and the programs it produces use only what the firmware already has.

| Resource | Today | Consequence |
| --- | --- | --- |
| Flash | Firmware uses 11,510 of 32,256 bytes, including the 922-byte maze | About 21.6 KB for the compiler and firmware changes once the maze is no longer built in |
| SRAM | 64 KB on two chips, for code and data | Compiler, source, tables, output and stack share it |
| Instruction cache | 256 bytes. A jump outside it reloads all of it, about 3 ms (estimate) | Cache reload needs to be faster |
| Memory access | 32-bit load and store only | `char` access is built from 32-bit loads and stores |
| Display | Serial window on the PC | Line-based editing only |

## What the user sees

```
MPC C
> 10 int main() {
> 20   putchar('A')
> 30 }
> run
line 20: ';' expected
> edit 20
> 20   putchar('A');
> run
A
HALTED

STARTING VM

MPC C
>
```

| Input | Effect |
| --- | --- |
| `20 text` | Add line 20, or replace it |
| `20` | Delete line 20 |
| `edit 20` | Bring line 20 back for changes, with the cursor at its end |
| `list`, `list 20`, `list 20-80` | Print lines |
| `renum` | Renumber lines 10, 20, 30... |
| `new` | Erase the program after a `y` confirmation |
| `run` | Compile, and run if there are no errors |

- Line numbers are 1 to 65535. A line holds up to 95 characters, including its number.
- Enter accepts the line. Backspace deletes the last character, and repeats while held. Escape abandons the line.
- **Ctrl+C** (left Ctrl) stops a running C program.
- A missing `;` or bracket is reported on the line where it belongs, not on the line of the next symbol.
- `HALTED` and `STARTING VM` are the firmware's existing messages. They stay because every program ends through the normal `HALT` path, which rewrites the compiler image. A program that damaged the image therefore cannot break the prompt.
- A serial window that ignores backspace, such as the Arduino IDE's, will show corrected characters next to the old ones. `list` shows the real line.

## Language

**Included**

- `int` (32-bit signed), `char` (8-bit, unsigned), `void` functions, pointers to any depth, one-dimensional arrays.
- Globals with constant initializers, including `{1, 2, 3}` lists and strings. Local scalars may have any initializer, and `for` may declare its variable.
- Functions with parameters, recursion and prototypes. A function must be declared before it is used.
- `if`/`else`, `while`, `for`, `break`, `continue`, `return`, blocks.
- Assignment and compound assignment, `?:`, `||`, `&&`, `|`, `^`, `&`, equality and relational operators, shifts, `+ - * / %`, unary `- ! ~ * &`, `++` and `--` before or after, indexing and calls. C precedence, short-circuit evaluation and scaled pointer arithmetic.
- Decimal, hexadecimal, character and string constants, with `\n \r \t \b \0 \\ \' \"`.
- `#define NAME constant`, and both comment styles.

**Left out:** `struct`, `union`, `enum`, `typedef`, `switch`, `do`, `goto`, `unsigned`, floating point, casts, `sizeof`, the comma operator, function pointers, macros with arguments, `#include`. Using one is a compile error.

**Built-in functions**

| Function | Behavior |
| --- | --- |
| `putchar(c)` | Send a character. `\n` is sent as CR LF so every terminal shows it correctly |
| `puts(s)` | Send a string and a new line |
| `putnum(n)` | Send a signed decimal number |
| `getchar()` | Wait for a key and return its character. No echo |
| `gets(buf, size)` | Read an edited line from the keyboard and return its length |
| `keydown(code)` | 1 while a PS/2 key is held, as `KBHDN` |
| `serial_read()` | Next serial byte, or -1 |
| `serial_write(b)` | Send one raw byte |
| `millis()` | Milliseconds since power-on |
| `exit()` | End the program. Returning from `main` does the same |

Division by zero and large shifts behave as the VM instructions do today.

## Memory map

| Address | Use |
| --- | --- |
| `0x0000-0x3DFF` | Compiler image, including the routines behind the built-in functions |
| `0x3E00-0x3FFF` | The image's variables |
| `0x4000-0x400F` | Unused. The boot memory test writes to `0x4000` |
| `0x4010-0x7FFF` | Source: header, then lines in order (about 16 KB) |
| `0x8000-0xFFFF` | Compiling: output grows up, symbol table and compiler stack grow down. Running: code, globals, then the stack from the top down |

- Each source line is stored as a 2-byte number, a 1-byte length and its text.
- The boot memory test writes only to `0`, `32`, `64` ... `0x4000` on chip 0 and to the matching addresses on chip 1. None fall in the source area, so source should survive the reset button, and the reset that opening a serial window causes. The header has a marker. At start the compiler walks the lines and begins with an empty program if they are not valid.
- Tables and output meeting is an `out of memory` error. A full source area refuses the new line and keeps the old program.

## Working within the ISA

- **Byte load:** `LD` at the byte's address, then `SHR` by 24. Memory is big-endian and unaligned access works.
- **Byte store:** `LD`, replace the top byte, `ST`. The three bytes after it are written back unchanged.
- **Keyboard:** the compiler image scans keys with `KBHDN`, finds new presses, applies Shift and repeats held keys using `MILLIS`. The scan loop fits in the instruction cache. A key pressed and released while the machine is busy, such as during a compile, is missed.
- **Key map:** ABNT2. `'` `"` is `0x0E`, `[` `{` is `0x5B`, `]` `}` is `0x5D`, `\` `|` is `0x61`, `~` `^` is `0x52`, `;` `:` is `0x4A`, `/` `?` is `0x51`, `=` `+` is `0x55`. `~` and `^` appear at once and do not act as dead keys. Accents and cedilla are ignored.
- **Ctrl+C:** the compiler adds a short `KBHDN` check to every loop it generates, and the built-in functions that wait for a key check it too. It stops C programs only. Endless recursion is not caught and needs the reset button.

## Firmware changes

- **Faster memory access.** Put both chips in sequential mode during `setup()`. Reload the cache in one burst, and do 32-bit loads and stores in one burst. Results are the same as today. A burst must be split where chip 0 meets chip 1, and addresses past the end must still read as 0 and ignore writes.
- **Built-in program.** The compiler image replaces the maze in `prog`. The maze generator and its image header stay in the project.

`PS2_KB` and `VM_KeyboardText` are not changed.

The calculator generator already disagrees with the firmware: it uses opcodes 26 and 27 for instructions that are now `CALL` and `RET`. This work does not fix it.

## The compiler

- One pass over the source, writing bytecode directly to SRAM with forward jumps patched afterwards. No syntax tree and no separate assembler.
- Built by `MPC-328P_Firmware/build_c_compiler.py`, in the style of the existing generators. It writes `c_compiler_image.h` for the firmware and `CPP_MODEL/examples/c_compiler.bin` for the model, and fails if the image exceeds 16 KB.
- Register 22 is the stack pointer and 23 the frame pointer, as the firmware defines. The stack pointer starts at `0x10000`.
- The caller pushes arguments and removes them after the call. The result is in register 0. A call may change every register except 22 and 23, so the caller saves live temporaries.
- Code that runs together is placed together, to keep cache reloads down.

## Desktop model changes

- Add the six stack instructions that the firmware has and the model lacks.
- Add the two ABNT2 keys missing from its table (Windows scan codes `0x73` and `0x7E`).
- Make backspace erase in the output pane.
- For headless tests, add an option that types a text file as key presses on an ABNT2 keyboard.
- Update the README.

## Testing

- **Instructions:** model tests for opcodes 26 to 31.
- **Editor:** type scripted sessions into the model and compare the output. Cover add, replace, delete, edit, renumber, full memory, and source surviving `HALT`.
- **Compiler:** small C programs for each language feature, with expected output. Where a program is also valid on the PC, compare with GCC's result.
- **Errors:** one program per error message, checking the line number.
- **Firmware:** it must compile for the Uno and fit in flash. The burst splitting is tested on the PC across `0x7FFF/0x8000` and past `0xFFFF`.
- **On the board, by the owner:** typing feel and key map, Ctrl+C, source surviving reset, and compile time.

Compile time should be roughly 10 lines per second with faster cache reloads. This is an estimate until it is measured on the board.

## Approaches

**Source input.** Serial from the PC leaves more memory and allows a normal editor. The PS/2 keyboard makes the machine stand alone but needs an editor. *Decided: PS/2 keyboard.*

**Editor.** Numbered lines are small and work in almost any serial window. A full-screen editor is nicer for long programs but costs flash and needs a real terminal. *Decided: numbered lines.*

**How the compiler is made.** Proposed: hand-written bytecode.

1. *Hand-written VM bytecode.* The compiler is an ordinary program for this machine, can be swapped like any other, and is compact. It is the most laborious to write.
2. *C++ inside the firmware.* Easier to write and several times faster to run, but it is a firmware feature and not a program for the machine. It would also share the ATmega's 2 KB of RAM.
3. *C, compiled to VM bytecode by a new PC tool.* Pleasant to write, but needs a second compiler, and the result would probably not fit in flash.

## Left to the builder

Register allocation, symbol table layout, exact error wording, the order of the image, and how the generator is split into files. If flash runs short, cut `renum` first, then `edit`.
