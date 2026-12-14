# MPC-328P desktop model

The Windows model runs bytecode the way `MPC-328P_Firmware.ino` does on the board, alongside a native Serial Monitor. Its code uses C functions, structs, and Win32 threads. The original `vm.cpp` filename is retained and compiled as GNU C11. The monitor displays exactly the bytes the board sends: the firmware's boot banner, `STARTING VM`, the VM's `SEROUT` bytes, and `HALTED`. The HALT register dump goes to the diagnostic stream, not serial.

## Build and run

Use the installed MSYS2 MinGW-w64 GCC compiler. Thread synchronization uses Win32 functions; there is no C++ runtime dependency.

```powershell
cd CPP_MODEL
.\build.ps1
.\build\vm.exe .\prog.bin
```

The executable is **`CPP_MODEL\build\vm.exe`**. An existing `CPP_MODEL\vm.exe` from older builds is not the updated model. No MSYS2 DLLs need to be copied beside the executable.

Open **CPP_MODEL** as the VS Code folder. F5 offers:

- **MPC model: Serial Monitor** — runs the existing `prog.bin`.
- **MPC model: C compiler** — runs `examples/c_compiler.bin`, the on-board C compiler.
- **MPC model: Serial echo demo** — runs `examples/serial_echo.bin`; enter text or hex bytes and press Send or Enter to receive the same bytes back.
- **MPC model: Starship demo** — runs `examples/serial_starship.bin`, an interactive space combat game using all three serial instructions.

Both configurations build the complete application through `build.ps1`, regardless of the active editor file. Set a breakpoint in `execute_vm()` to inspect registers. The GUI and UART threads continue while only the VM thread runs or waits; a debugger configured to suspend every process thread also suspends the simulated UART, just as pausing the whole emulator would.

The interpreter keeps the firmware's instruction labels, computed-goto dispatch, operand fetches, 256-byte instruction cache, inline jump logic, and arithmetic. It adds a stop check at instruction boundaries so closing the window can stop an endless program, and reports an opcode above 31 as an error (the firmware would jump through memory past its dispatch table). Serial transport, the PS/2 keyboard, the GUI, and desktop startup are separate `.c` files.

## Board model

- **Memory**: two 32 KB SPI SRAMs, 64 KB in all. VM addresses `0..32767` are chip 0 and `32768..65535` chip 1. Reads at 65536 or above return 0 and writes there are ignored, as in `readByte()`/`writeByte()`.
- **Boot**: `setup()` prints its banner and runs `test_SRAM_size()` on each chip. The probe writes `0xAA` at address 0, then `0x55` at 32, 64, ... 16384 and at 32768, which wraps to 0. Those `0x55` bytes stay in SRAM. The model starts SRAM at zero; real SRAM powers up with random contents.
- **Restart**: `loop()` prints `STARTING VM`, writes the program to SRAM from address 0 and runs it. After `HALT` it prints `HALTED` and does it again. Registers and SRAM beyond the program are not cleared between runs. The window restarts forever like the board; `--halts N` stops after N HALTs, and headless runs stop after the first by default.
- **Arithmetic**: AVR libgcc results where C leaves them undefined. Dividing by zero gives quotient `0xFFFFFFFF` and remainder = dividend (signed: quotient 1 for a negative dividend). `INT_MIN / -1` gives `INT_MIN` remainder 0. Shifts use the low byte of the count: 32..128 shift everything out (`SAR` fills with the sign) and 129..255 do not shift.
- **Time**: `MILLIS` is real elapsed time since the model started plus the 2000 ms `delay()` in `setup()`. SPI and CPU time are not modelled, so programs run much faster than on the board.

Double-clicking `build\vm.exe` loads `prog.bin` from the current folder or the model folder. To run another binary, pass its path as the first argument. The program stands in for the firmware's `prog[]` array. An empty program or one larger than the 65536-byte external SRAM is rejected with an error message.

## On-board C compiler

The firmware boots into a prompt where you type a C program on the PS/2 keyboard and run it. The prompt, line editor, compiler and built-in functions are one 15.5 KB VM program that uses only the existing instructions. In the model, select **MPC model: C compiler** or run `build\vm.exe examples\c_compiler.bin`, then click the output pane to type. The keyboard is read as **ABNT2**, whatever layout Windows uses.

```
> 10 int main() {
> 20   puts("hello");
> 30 }
> run
hello
```

| Input | Effect |
| --- | --- |
| `20 text` | Add or replace line 20. `20` alone deletes it. Lines hold 95 characters. |
| `edit 20` | Bring line 20 back for changes, with the cursor at its end. |
| `list`, `list 20`, `list 20-80` | Print lines. |
| `renum` | Renumber lines 10, 20, 30... |
| `new` | Erase the program, after a `y`. |
| `run` | Compile and run, or show the first error and its line. |

Backspace deletes, Escape abandons the line, and **left Ctrl+C** stops a running program. Endless recursion needs the reset button. The source stays in SRAM after a program ends but is lost at power-off; `list` prints it for copying.

**Language**: `int` (32-bit), `char` (unsigned), pointers, one-dimensional arrays, globals with constant initializers, functions with recursion and prototypes, `if`, `while`, `for`, `break`, `continue`, `return`, `#define NAME constant`, both comment styles, and all the C integer operators except `sizeof`, casts and the comma. `struct`, `enum`, `typedef`, `switch`, `do`, `goto`, `unsigned`, floating point and `#include` are not supported. Local arrays cannot have initial values, and global arrays hold numbers or one string, not a list of strings.

| Function | Behavior |
| --- | --- |
| `putchar(c)`, `puts(s)`, `putnum(n)` | Print a character, a string and a new line, or a decimal number. New lines are sent as CR LF. |
| `getchar()` | Wait for a key and return its character, without echo. |
| `gets(buffer, size)` | Read an edited line from the keyboard and return its length. |
| `keydown(code)`, `millis()` | As `KBHDN` and `MILLIS`. |
| `serial_read()`, `serial_write(b)` | As `SERIN` (-1 when empty) and `SEROUT`. |
| `exit()` | End the program, as returning from `main` does. |

Memory: image `0000-3DFF`, its variables to `3FFF`, source `4010-7FFF`, compiled code and data from `8000`, stack from the top down. There are no checks for bad pointers or stack overflow.

The sources are in `MPC-328P_Firmware/c_compiler/`. After changing them, run `python MPC-328P_Firmware\build_c_compiler.py` from the repository root; it writes `c_compiler_image.h` for the firmware and `examples/c_compiler.bin` for the model. The image has 46 bytes to spare, so an addition needs something else made smaller.

## Starship demo

Select **MPC model: Starship demo** in VS Code and press F5, or run `build\vm.exe examples\serial_starship.bin`. Use Text mode at **115200 baud**. Send one-letter commands; uppercase and lowercase work, and all line-ending settings are accepted.

| Command | Action |
| --- | --- |
| `s` | Scan: show sector, hull, energy, enemy hull, and kills. |
| `f` | Fire: spend 10 energy to deal 20 damage. A surviving enemy returns fire for 10 hull. |
| `r` | Repair: spend 15 energy to restore up to 20 hull. |
| `j` | Jump after destroying the enemy; enter another sector and recover up to 30 energy. |
| `n` | Start a new mission, including after game over. |
| `h` or `?` | Show commands and costs. |
| `q` | End the mission and HALT; the board then restarts the game. |

Try sending `fffsj`: destroy the first enemy, inspect your ship, then jump. Commands can also be sent individually. The game polls `SERAVAIL`, receives commands with `SERIN`, and emits its ASCII ship, command echo, messages, and decimal status values with `SEROUT`. All game logic runs in the 2203-byte VM program; there are no game-specific changes to the interpreter or host application. Your existing `prog.bin` is unchanged.

The readable C generator is `examples/build_serial_starship.c`. Rebuild the bytecode from the CPP_MODEL folder with:

```powershell
& C:\msys64\mingw64\bin\gcc.exe -std=gnu11 -Wall -Wextra -Werror examples\build_serial_starship.c -o build\build_serial_starship.exe
.\build\build_serial_starship.exe .\examples\serial_starship.bin
```

Run its interaction tests with `python tests\test_serial_starship.py`.

## Serial, keyboard and timer instructions

Registers are 32-bit, and each of these instructions has a one-byte opcode followed by one-byte register indexes (`0..23`).

| Instruction | Encoding | Behavior |
| --- | --- | --- |
| `SEROUT r` | `14 rr` (hex), opcode 20 | Queue the low eight bits of register `r` as one raw byte. Do not print a decimal value or add a newline. |
| `MOV dst, src` | `15 dd ss` (hex), opcode 21 | Existing register copy, unchanged. |
| `SERIN r` | `16 rr` (hex), opcode 22 | Consume one received byte into `r`, zero-extended to `0..255`. If RX is empty, immediately store `0xFFFFFFFF`. |
| `SERAVAIL r` | `17 rr` (hex), opcode 23 | Store the number of bytes currently buffered in RX (`0..63`) into `r`, without consuming any bytes. |
| `KBHDN t, c` | `18 tt cc` (hex), opcode 24 | Store 1 in `t` if the PS/2 key whose code is in `c` is held, else 0. |
| `MILLIS t` | `19 tt` (hex), opcode 25 | Store `millis()` in `t`. |

The stack instructions use `r22` as the stack pointer (SP) and `r23` as the frame pointer (FP). The program sets SP first. The stack grows down in 4-byte steps.

| Instruction | Encoding | Behavior |
| --- | --- | --- |
| `CALL a` | `1A aa` (hex), opcode 26 | Push the address of the next instruction and jump to the address in `a`. |
| `RET` | `1B` (hex), opcode 27 | Pop an address and jump to it. |
| `PUSH r` / `POP r` | `1C rr` / `1D rr` (hex), opcodes 28 and 29 | Push or pop a register. |
| `ENTER s` | `1E ss` (hex), opcode 30 | Push FP, set FP to SP, then subtract `s` from SP. |
| `LEAVE` | `1F` (hex), opcode 31 | Set SP to FP, then pop FP. |

`KBHDN` matches `ps2_keyboard_key_down()`: codes are Scan Code Set 2, plus `0x100` for `E0` keys (Up `175`, Down `172`, Left `16B`, Right `174`, R `2D`). The register is truncated to 16 bits, and codes of `0x200` and above, including Pause, always give 0. In the window, click the output pane and the PC keyboard acts as the PS/2 keyboard; keys are released when the pane loses focus. Headless runs use `--key-events`.

`SERIN` matches `Serial.read()`, including its nonblocking `-1` result. A received `FF` byte becomes `0x000000FF`, so it is distinguishable from an empty read. Bytecode should poll the sentinel before treating the register as a received byte. There is no automatic echo: the echo example explicitly executes `SERIN` and `SEROUT`.

`SERAVAIL` matches `Serial.available()`: it reports only bytes already received into the MCU's RX ring. Bytes still queued on the host or traveling over the wire are not included. Querying the count does not remove bytes; a subsequent `SERIN` consumes the next byte and reduces the count.

## Monitor controls

- **Text (UTF-8)** sends the UTF-8 encoding of the entered text. **Hex bytes** sends raw bytes, including `00`, `80`, and `FF`; examples: `00 41 7F FF`, `00417FFF`, or `0x00, 0xFF`.
- Choose **No line ending**, **LF**, **CR**, or **CRLF**. These bytes are appended when Send or Enter is pressed, including when the message field is empty.
- **Hex display** shows exact received bytes. Text display decodes UTF-8, displays control characters as control pictures, and normalizes CR/LF for readability. Display formatting never changes the underlying serial bytes.
- **Clear output** clears terminal history; it does not clear the MCU's RX/TX buffers. The monitor retains the most recent 128 KiB of output so a continuously transmitting VM does not exhaust desktop memory.
- Click the **output pane** to type on the PS/2 keyboard. The status line shows `PS/2 ready` while it has focus.
- Status shows VM state and restarts, RX/TX software-buffer occupancy, RX overflow drops, and link errors. Closing the window cancels a busy VM or blocked `SEROUT` and joins its worker thread.

## Arduino AVR behavior

The implementation follows the Arduino AVR core's [HardwareSerial](https://github.com/arduino/ArduinoCore-avr/blob/master/cores/arduino/HardwareSerial.cpp), [buffer definitions](https://github.com/arduino/ArduinoCore-avr/blob/master/cores/arduino/HardwareSerial.h), and [receive interrupt handler](https://github.com/arduino/ArduinoCore-avr/blob/master/cores/arduino/HardwareSerial_private.h).

- RX and TX each use a 64-byte ring with **63 usable slots**. New RX bytes are discarded when the ring is full; unread bytes keep their order.
- The UART's transmit data and shift registers are separate from the TX software ring. `SEROUT` returns after accepting a byte, and waits only when the TX ring is full. It never drops TX bytes to make room.
- A dedicated UART worker advances incoming and outgoing frames independently of the VM and Windows message loop. Host input waits in a separate host-side queue and crosses the simulated wire at the selected baud rate; it is not inserted instantly into MCU SRAM.
- Communication is full duplex, **8N1**, with ten bit-times per byte. MCU timing uses the AVR 16 MHz baud-divider calculation, including Arduino's 57600-baud exception. When the run ends, pending TX drains through the final stop bit and the terminal stays open for inspection.
- MCU baud defaults to **115200**. Use `--baud N` to model a different `Serial.begin(N)`. The monitor's baud selector changes the host endpoint only; it does not change the MCU baud. Match the endpoints for reliable communication.

This is a byte-level peripheral model with interrupts logically enabled, not a cycle-accurate ATmega CPU or electrical UART simulation. Host scheduling does not reproduce individual ISR latency, parity/noise faults, or CPU-cycle timing. Baud mismatch beyond 5% is represented by dropped frames and link-error counts, rather than reproducing the exact corrupted bit pattern. Standard byte ordering, buffering, overflow, empty-read behavior, baud pacing, and TX backpressure are modeled.

## Verification

```powershell
.\build.ps1 -Test
```

This compiles and runs deterministic UART tests, threaded full-duplex tests, bytecode-level integration tests, and C compiler tests that check random programs against GCC. It also builds the real firmware sketch for the PC, with simulated SRAM chips, and runs the compiler on it. Python is needed only for the integration tests and example generator.

The headless interface writes raw serial output and a JSON VM-state snapshot for reproducible checks:

```powershell
.\build\vm.exe program.bin --headless --input-hex "00 80 FF" `
    --output-file received.bin --state-file state.json --max-instructions 100000
.\build\vm.exe maze.bin --headless --key-events "20000:+174,60000:-174" --max-instructions 400000
```

`--type-file FILE` types a text file on an ABNT2 keyboard, making one key change every two keyboard scans. It counts scans by the program's `KBHDN` queries of Enter (`5A`). Byte `03` in the file is Ctrl+C.

`--key-events` presses (`+`) or releases (`-`) a PS/2 code, in hex, when the instruction count reaches the given number; the example holds Right. `--halts N` sets how many HALTs end the run (0 = never). The state file also records the number of HALTs.

Headless test input is sent through the UART's virtual clock **before** VM execution starts; the same 63-byte RX limit and overflow rule apply. The UART worker then handles VM output. Without `--output-file`, serial bytes go to standard output. Exit codes are 0 after the requested HALTs, 1 for an error, and 2 for an instruction limit; closing an interactive monitor is a normal exit. Omitting `--max-instructions` permits an unlimited VM run.

`examples/build_serial_echo.py` rebuilds the checked-in echo example without an assembler. Existing `prog.bin`, `pi_8instr.bin`, and `pi_20instr.bin` are left intact.
