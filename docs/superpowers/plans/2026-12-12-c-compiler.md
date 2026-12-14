# On-board C Compiler Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A prompt, line editor and C compiler that run as one VM program on the MPC-328P.

**Architecture:** VM assembly sources are assembled by a Python generator into one image at address 0. The image holds the prompt, keyboard reader, one-pass compiler and runtime routines. Compiled code goes to `0x8000` and runs from there.

**Tech Stack:** Python 3 (generator, tests), GNU C11 (desktop model), Arduino AVR (firmware).

**Spec:** `docs/superpowers/specs/2026-12-12-c-compiler-design.md`

## Global Constraints

- The ISA does not change: no new opcodes, no change to opcodes 0 to 31.
- Image at most 16 KB (`0x0000-0x3FFF`), including its variables. Source `0x4010-0x7FFF`. Output from `0x8000`.
- `PS2_KB` and `VM_KeyboardText` are not changed.
- Nothing is committed; the owner commits.

## Review Focus

- A line that does not fit in source memory: refused, and the old program is kept.
- A key still held when a program ends or Ctrl+C is pressed: it must not type into the prompt.
- Calls inside larger expressions (`a + f(b) * g(c)`): live values survive.
- A block comment, string or brace left open at the end of the source: an error, not a hang.
- `char` stores next to other data: neighbouring bytes are unchanged.

### Task 1: Desktop model

**Files:** modify `CPP_MODEL/vm.cpp`, `vm_support.h`, `desktop_app.c`, `ps2_sim.c`, `ps2_sim.h`, `serial_monitor.c`; test `CPP_MODEL/tests/test_vm_stack.py`

**Produces:** opcodes 26 to 31; option `--type-file PATH` (ABNT2 key presses; byte `0x03` is Ctrl+C; one key change every two keyboard scans, counted by `KBHDN` queries of Enter, `0x5A`).

- [x] Write tests for each stack opcode: nested `CALL`/`RET`, `PUSH`/`POP` order, `ENTER`/`LEAVE` restoring SP and FP. Run and see them fail on opcode 26.
- [x] Add the opcodes with the firmware's behavior, then the option, the two ABNT2 scan codes and backspace in the output pane.
- [x] Run `.\build.ps1 -Test`. Expected: all pass.

### Task 2: Assembler, keyboard reader and prompt

**Files:** create `MPC-328P_Firmware/build_c_compiler.py`, `MPC-328P_Firmware/c_compiler/assembler.py`, `prompt.asm`, `keyboard.asm`; test `CPP_MODEL/tests/test_c_compiler.py`

**Consumes:** `--type-file`. **Produces:** `assemble(paths) -> (bytes, labels)`; asm routines `getkey` (character in r0), `readline`, `putch`, `putdec`.

- [x] Write session tests: add, replace, delete, `list` ranges, `edit`, `renum`, `new`, full source memory, source kept across `HALT`, invalid source area at power-on.
- [x] Implement, then run the tests. Expected: all pass.

### Task 3: Compiler and runtime

**Files:** create `MPC-328P_Firmware/c_compiler/compiler.asm`, `runtime.asm`; extend `test_c_compiler.py`

**Consumes:** Task 2's routines. **Produces:** `compile`, reached by `run`; the built-in functions in the spec.

- [x] Write tests: one program per language feature, random expressions checked against GCC, one program per error with its line number, every Review Focus line, Ctrl+C in a loop and in `getchar`.
- [x] Implement, then run the tests. Expected: all pass.

### Task 4: Firmware

**Files:** modify `MPC-328P_Firmware/MPC-328P_Firmware.ino`; create generated `c_compiler_image.h`, `CPP_MODEL/examples/c_compiler.bin`

- [x] Replace the `prog` bytes with the image. Set both SRAMs to sequential mode in `setup()`. Use bursts for cache reloads and 32-bit access, split at the chip boundary.
- [x] Check the burst code on the PC against byte-by-byte access, including `0x7FFD-0x8000` and `0xFFFD` upward.
- [x] Compile for the Uno. Expected: fits in 32,256 bytes.

### Task 5: README

- [x] Document the prompt, language, limits, generator and `--type-file` in `CPP_MODEL/README.md`.
