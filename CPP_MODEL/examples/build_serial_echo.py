"""Build a bytecode serial echo program using the MPC instruction encoding.

Run with Python; the default output is serial_echo.bin beside this script.
The program prints a banner, then polls SERIN without blocking and echoes each
received byte unchanged, including binary 0x00 and 0xFF. Empty reads are skipped.
"""

from __future__ import annotations

import argparse
from pathlib import Path


LDI = 3
JMPNZ = 6
JMPLT = 7
SEROUT = 20
SERIN = 22


def build_program() -> bytes:
    program = bytearray()
    labels: dict[str, int] = {}
    fixups: list[tuple[int, str]] = []

    def emit(*values: int) -> None:
        program.extend(values)

    def ldi(register: int, value: int | str) -> None:
        emit(LDI, register)
        if isinstance(value, str):
            fixups.append((len(program), value))
            value = 0
        program.extend(value.to_bytes(4, "big"))

    # r0: byte; r1: empty sentinel; r2/r3: branch targets; r4: true.
    ldi(1, 0xFFFFFFFF)
    ldi(2, "poll")
    ldi(3, "send")
    ldi(4, 1)

    for value in b"MPC serial echo ready\r\n":
        ldi(0, value)
        emit(SEROUT, 0)

    labels["poll"] = len(program)
    emit(SERIN, 0)
    emit(JMPLT, 0, 1, 3)  # A valid byte is unsigned-less-than 0xFFFFFFFF.
    emit(JMPNZ, 4, 2)

    labels["send"] = len(program)
    emit(SEROUT, 0)
    emit(JMPNZ, 4, 2)

    for offset, label in fixups:
        program[offset : offset + 4] = labels[label].to_bytes(4, "big")
    return bytes(program)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "output",
        nargs="?",
        type=Path,
        default=Path(__file__).with_name("serial_echo.bin"),
    )
    args = parser.parse_args()
    program = build_program()
    args.output.write_bytes(program)
    print(f"Wrote {len(program)} bytes to {args.output}")


if __name__ == "__main__":
    main()
