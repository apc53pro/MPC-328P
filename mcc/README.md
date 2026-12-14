# mcc: a C compiler for the MPC-328P VM

A C compiler, written in C, that runs on the PC and produces bytecode for the VM in
`MPC-328P_Firmware/MPC-328P_Firmware.ino`. It is built one language feature at a time.

## Tools and how the tests call them

| Tool | Command | On success | On error |
| --- | --- | --- | --- |
| `build/mcc.exe` | `mcc prog.c -o prog.asm` | writes VM assembly, exits 0 | message on stderr, exits non-zero, must not crash |
| `build/masm.exe` | `masm prog.asm -o prog.bin` | writes bytecode, exits 0 | message on stderr, exits non-zero |
| `CPP_MODEL/build/vm.exe` | run by the test runner | | |

If `mcc` writes bytecode itself, with no assembler, run the tests with `--direct`; then
`mcc prog.c -o prog.bin` is the only build step.

## Running the tests

Build the model first (`CPP_MODEL\build.ps1`), then from the repository root:

```powershell
python mcc\tests\run_tests.py              # every stage
python mcc\tests\run_tests.py --stage 1    # stages up to 1
python mcc\tests\run_tests.py -v return_2  # one test, by name
```

Generated `.asm`, `.bin`, serial output and VM state files are kept in `mcc/build/tests/`.

## Writing tests

- `tests/stage_N/valid/*.c` must compile and run. Its first line gives `main`'s return value,
  read from `r0` at `HALT`: `// expect: 42`. Negative values work. An optional
  `// output: text\n` line also checks what the program sends over serial.
- `tests/stage_N/invalid/*.c` must be rejected with a non-zero exit status, without a crash.

## Program conventions

- Startup code at address 0 sets SP (`r22`) to `0x10000`, calls `main`, then `HALT`s.
- `r0` holds return values. `r22` is SP, `r23` is FP, and `r12` holds jump and call addresses.
- The caller pushes arguments right to left and removes them after the call.
  After `ENTER`: `[FP]` old FP, `[FP+4]` return address, `[FP+8]` first argument,
  locals at `[FP-4]` and below.
