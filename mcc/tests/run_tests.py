"""Test runner for mcc, the C compiler for the MPC-328P VM.

For each test program it runs:  mcc prog.c -o prog.asm
                                masm prog.asm -o prog.bin
                                vm.exe prog.bin --headless ...
and checks the result. Outputs are kept in mcc/build/tests/ for inspection.

Test layout:
    tests/stage_N/valid/*.c     must compile and run. The first line says what to expect:
                                    // expect: 2
                                r0 at HALT must equal it (main's return value).
                                An optional "// output: text" line also checks what the
                                program sends over serial, with \\n, \\r, \\t, \\\\ escapes.
    tests/stage_N/invalid/*.c   the compiler must reject: exit with a non-zero status.

Usage:
    python tests/run_tests.py                 every stage
    python tests/run_tests.py --stage 3       stages 1 to 3
    python tests/run_tests.py --only 3        stage 3 alone
    python tests/run_tests.py --direct        mcc writes the .bin itself; no masm step
    python tests/run_tests.py -v              print each test, passed or not
    python tests/run_tests.py return_2        only tests whose name contains "return_2"
"""

import argparse
import json
import os
import re
import subprocess
import sys
from pathlib import Path

MCC_DIR = Path(__file__).resolve().parents[1]
REPO = MCC_DIR.parent
EXE = ".exe" if os.name == "nt" else ""
DEFAULTS = {
    "mcc": MCC_DIR / "build" / f"mcc{EXE}",
    "masm": MCC_DIR / "build" / f"masm{EXE}",
    "vm": REPO / "CPP_MODEL" / "build" / f"vm{EXE}",
}
TIMEOUT = 60  # seconds for any one step
STAGE = re.compile(r"stage_(\d+)$")


class Failure(Exception):
    pass


def run(command, what):
    """Run a command; return it so the caller can check its status and output."""
    try:
        return subprocess.run([str(part) for part in command], capture_output=True, timeout=TIMEOUT)
    except FileNotFoundError:
        raise Failure(f"{what} not found: {command[0]}")
    except subprocess.TimeoutExpired:
        raise Failure(f"{what} took over {TIMEOUT} s: {' '.join(map(str, command))}")


def output_of(result):
    """The last lines a command printed, indented under the failure message."""
    text = (result.stdout + result.stderr).decode("utf-8", "replace").strip()
    lines = text.splitlines()[-15:] or ["(it printed nothing)"]
    return "\n" + "\n".join("      " + line for line in lines)


def expectations(source):
    expect, output = None, None
    for line in source.read_text().splitlines():
        match = re.match(r"\s*//\s*(expect|output):\s?(.*)$", line)
        if not match:
            continue
        if match[1] == "expect":
            expect = int(match[2].strip(), 0)
        else:
            output = match[2].encode().decode("unicode_escape").encode("latin-1")
    if expect is None:
        raise Failure(f"no '// expect: N' line in {source.name}")
    return expect, output


def build(args, source, out):
    """Compile, and assemble unless --direct. Return the compiler's result and the .bin path."""
    binary = out / (source.stem + ".bin")
    asm = out / (source.stem + ".asm")
    for stale in (asm, binary):
        stale.unlink(missing_ok=True)
    target = binary if args.direct else asm
    compiled = run([args.mcc, source, "-o", target], "compiler")
    if compiled.returncode == 0 and not args.direct:
        if not asm.exists():
            raise Failure(f"compiler exited 0 but wrote no {asm.name}")
        assembled = run([args.masm, asm, "-o", binary], "assembler")
        if assembled.returncode != 0:
            raise Failure(f"assembler failed on {asm}{output_of(assembled)}")
    return compiled, binary


def check_valid(args, source, out):
    expect, expected_output = expectations(source)
    compiled, binary = build(args, source, out)
    if compiled.returncode != 0:
        raise Failure(f"compiler rejected a valid program{output_of(compiled)}")
    if not binary.exists():
        raise Failure(f"no {binary.name} was produced")
    state_file, serial_file = out / (source.stem + ".json"), out / (source.stem + ".serial")
    state_file.unlink(missing_ok=True)
    ran = run([args.vm, binary, "--headless", "--state-file", state_file, "--output-file", serial_file,
               "--max-instructions", args.max_instructions], "VM")
    if not state_file.exists():
        raise Failure(f"VM wrote no state file{output_of(ran)}")
    state = json.loads(state_file.read_text())
    if ran.returncode == 2:
        raise Failure(f"no HALT within {args.max_instructions} instructions (endless loop?)")
    if ran.returncode != 0 or state["error"]:
        raise Failure(f"VM error: {state['error']}{output_of(ran)}")
    r0 = state["registers"][0]
    if r0 != expect & 0xFFFFFFFF:
        signed = r0 - (1 << 32) if r0 & 0x80000000 else r0
        raise Failure(f"r0 = {signed}, expected {expect}   (see {binary.with_suffix('.asm')})")
    if expected_output is not None:
        sent = serial_file.read_bytes() if serial_file.exists() else b""
        # The firmware sends "STARTING VM" before the program and "HALTED" after it.
        sent = sent.partition(b"\nSTARTING VM\n")[2].rpartition(b"\nHALTED\n")[0]
        if sent != expected_output:
            raise Failure(f"serial output {sent!r}, expected {expected_output!r}")


def check_invalid(args, source, out):
    compiled, binary = build(args, source, out)
    if compiled.returncode == 0:
        raise Failure("compiler accepted a program it should reject")
    # A signal on Linux, or an NTSTATUS such as 0xC0000005 (access violation) on Windows.
    if compiled.returncode < 0 or (os.name == "nt" and compiled.returncode >= 0xC0000000):
        raise Failure(f"compiler crashed (status {compiled.returncode}) instead of reporting an error"
                      f"{output_of(compiled)}")


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("filter", nargs="?", default="", help="run only tests whose name contains this")
    parser.add_argument("--stage", type=int, help="run stages 1 to N")
    parser.add_argument("--only", type=int, help="run stage N alone")
    parser.add_argument("--direct", action="store_true", help="the compiler writes .bin itself")
    parser.add_argument("--mcc", type=Path, default=DEFAULTS["mcc"])
    parser.add_argument("--masm", type=Path, default=DEFAULTS["masm"])
    parser.add_argument("--vm", type=Path, default=DEFAULTS["vm"])
    parser.add_argument("--max-instructions", default="10000000")
    parser.add_argument("-v", "--verbose", action="store_true")
    args = parser.parse_args()

    stages = sorted((int(STAGE.match(d.name)[1]), d) for d in (MCC_DIR / "tests").iterdir()
                    if d.is_dir() and STAGE.match(d.name))
    stages = [(n, d) for n, d in stages
              if (args.only is None or n == args.only) and (args.stage is None or n <= args.stage)]
    passed, failed = 0, []
    for number, directory in stages:
        for kind, check in (("valid", check_valid), ("invalid", check_invalid)):
            for source in sorted((directory / kind).glob("*.c")):
                name = f"stage_{number}/{kind}/{source.stem}"
                if args.filter not in name:
                    continue
                out = MCC_DIR / "build" / "tests" / f"stage_{number}" / kind
                out.mkdir(parents=True, exist_ok=True)
                try:
                    check(args, source, out)
                except Failure as failure:
                    failed.append(name)
                    print(f"FAIL  {name}\n      {failure}")
                    continue
                passed += 1
                if args.verbose:
                    print(f"ok    {name}")
    print(f"\n{passed} passed, {len(failed)} failed")
    return 1 if failed or not passed else 0


if __name__ == "__main__":
    sys.exit(main())
