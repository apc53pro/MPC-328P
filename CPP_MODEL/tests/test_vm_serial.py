"""Exercise the compiled VM and its real serial worker without opening a GUI."""

import argparse
import json
from pathlib import Path
import subprocess
import tempfile
import unittest


EXE = Path(__file__).resolve().parents[1] / "build" / "vm.exe"

# What setup() prints after its SRAM probe finds two 32 KB chips.
BOOT = (b"\n--------TESTING SPI SRAM 0 --------\n--------SRAM 0 SIZE: 32768--------"
        b"\n--------TESTING SPI SRAM 1--------\n--------SRAM 1 SIZE: 32768--------")
START = b"\nSTARTING VM\n"
HALTED = b"\nHALTED\n"


def ldi(register, value):
    return bytes([3, register]) + (value & 0xFFFFFFFF).to_bytes(4, "big")


class VmSerialTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory(prefix="mpc328p_vm_serial_")
        self.addCleanup(temporary.cleanup)
        self.directory = Path(temporary.name)
        self.invocations = 0

    def run_vm(self, program, input_bytes=b"", limit=10000, extra=()):
        self.invocations += 1
        directory = self.directory / str(self.invocations)
        directory.mkdir()
        binary = directory / "program.bin"
        if program is not None:
            binary.write_bytes(program)
        state_file = directory / "state.json"
        output_file = directory / "serial.bin"
        result = subprocess.run(
            [str(EXE), str(binary), "--headless", "--input-hex", input_bytes.hex(),
             "--output-file", str(output_file), "--state-file", str(state_file),
             "--max-instructions", str(limit), *extra],
            capture_output=True, timeout=5, check=False,
        )
        state = json.loads(state_file.read_text()) if state_file.exists() else None
        output = output_file.read_bytes() if output_file.exists() else None
        return result, state, output

    def vm_output(self, output, halted=True):
        """Strip the firmware's boot banner, VM start line and HALT line."""
        self.assertTrue(output.startswith(BOOT + START), output[:200])
        output = output[len(BOOT + START):]
        if halted:
            self.assertTrue(output.endswith(HALTED), output[-40:])
            output = output[:-len(HALTED)]
        return output

    def assert_halted(self, result, state):
        self.assertEqual(result.returncode, 0, result.stderr.decode(errors="replace"))
        self.assertEqual(state["status"], "halted")
        self.assertEqual(state["error"], "")

    def test_empty_serin_returns_full_width_minus_one(self):
        result, state, output = self.run_vm(bytes([22, 0, 0]))
        self.assert_halted(result, state)
        self.assertEqual(state["registers"][0], 0xFFFFFFFF)
        self.assertEqual(state["instructions"], 2)
        self.assertEqual(self.vm_output(output), b"")

    def test_serin_distinguishes_binary_bytes_from_empty(self):
        program = bytes([22, 0, 22, 1, 22, 2, 22, 3, 0])
        result, state, _ = self.run_vm(program, bytes([0, 0x80, 0xFF]))
        self.assert_halted(result, state)
        self.assertEqual(state["registers"][:4], [0, 128, 255, 0xFFFFFFFF])
        self.assertEqual(state["serial"]["rx_received"], 3)

    def test_seravail_empty_buffer_stores_zero(self):
        program = ldi(7, 0xFFFFFFFF) + bytes([23, 7, 0])
        result, state, output = self.run_vm(program)
        self.assert_halted(result, state)
        self.assertEqual(state["registers"][7], 0)
        self.assertEqual(self.vm_output(output), b"")

    def test_seravail_queries_do_not_consume_bytes(self):
        program = bytes([23, 0, 23, 1, 22, 2, 23, 3,
                         22, 4, 23, 5, 22, 6, 23, 7, 0])
        result, state, output = self.run_vm(program, bytes([0, 0xFF, 0x80]))
        self.assert_halted(result, state)
        self.assertEqual(state["registers"][:8], [3, 3, 0, 2, 255, 1, 128, 0])
        self.assertEqual(self.vm_output(output), b"")

    def test_seravail_reports_retained_rx_bytes_after_overflow(self):
        program = bytes([23, 0, 23, 1, 22, 2, 23, 3, 0])
        result, state, output = self.run_vm(program, bytes(range(80)))
        self.assert_halted(result, state)
        self.assertEqual(state["registers"][:4], [63, 63, 0, 62])
        self.assertEqual(state["serial"]["rx_dropped"], 17)
        self.assertEqual(self.vm_output(output), b"")

    def test_seravail_operand_crosses_instruction_cache_boundary(self):
        program = bytearray(262)
        program[:15] = ldi(23, 255) + ldi(22, 1) + bytes([6, 22, 23])
        program[255:] = bytes([23, 0, 22, 1, 23, 2, 0])
        result, state, _ = self.run_vm(program, bytes([0xA5, 0xFF]))
        self.assert_halted(result, state)
        self.assertEqual(state["registers"][:3], [2, 0xA5, 1])

    def test_serout_writes_only_the_low_byte_without_formatting(self):
        values = [0x123400, 0x180, 0xFFFFFFFF, 10, 13]
        program = b"".join(ldi(0, value) + bytes([20, 0]) for value in values) + b"\0"
        result, state, output = self.run_vm(program)
        self.assert_halted(result, state)
        self.assertEqual(self.vm_output(output), bytes([0, 0x80, 0xFF, 10, 13]))
        self.assertEqual(state["serial"]["tx_transmitted"], len(output))

    def test_rx_keeps_oldest_63_bytes_and_discards_excess(self):
        program = bytes([22, 0, 20, 0]) * 63 + bytes([22, 1, 0])
        result, state, output = self.run_vm(program, bytes(range(80)))
        self.assert_halted(result, state)
        self.assertEqual(self.vm_output(output), bytes(range(63)))
        self.assertEqual(state["registers"][1], 0xFFFFFFFF)
        self.assertEqual(state["serial"]["rx_received"], 63)
        self.assertEqual(state["serial"]["rx_dropped"], 17)

    def test_tx_backpressure_and_halt_flush_preserve_more_than_65_bytes(self):
        expected = bytes(range(256))
        program = b"".join(ldi(0, value) + bytes([20, 0]) for value in expected) + b"\0"
        result, state, output = self.run_vm(program)
        self.assert_halted(result, state)
        self.assertEqual(self.vm_output(output), expected)
        self.assertEqual(state["serial"]["tx_transmitted"], len(output))
        self.assertEqual(state["serial"]["framing_errors"], 0)

    def test_serin_operand_crosses_instruction_cache_boundary(self):
        program = bytearray(260)
        program[:15] = ldi(23, 255) + ldi(22, 1) + bytes([6, 22, 23])
        program[255:] = bytes([22, 0, 20, 0, 0])
        result, state, output = self.run_vm(program, b"\xa5")
        self.assert_halted(result, state)
        self.assertEqual(state["registers"][0], 0xA5)
        self.assertEqual(self.vm_output(output), b"\xa5")

    def test_opcode_21_remains_mov_destination_then_source(self):
        program = ldi(1, 0x12345678) + bytes([21, 0, 1, 20, 0, 0])
        result, state, output = self.run_vm(program)
        self.assert_halted(result, state)
        self.assertEqual(state["registers"][:2], [0x12345678, 0x12345678])
        self.assertEqual(self.vm_output(output), b"x")

    def test_empty_program_is_rejected(self):
        result, state, _ = self.run_vm(b"")
        self.assertEqual(result.returncode, 1)
        self.assertIsNone(state)
        self.assertIn(b"Bytecode program is empty", result.stderr)

    def test_oversized_program_is_rejected(self):
        result, state, _ = self.run_vm(bytes(65537))
        self.assertEqual(result.returncode, 1)
        self.assertIsNone(state)
        self.assertIn(b"exceeds 65536-byte", result.stderr)

    def test_missing_program_is_rejected(self):
        result, state, _ = self.run_vm(None)
        self.assertEqual(result.returncode, 1)
        self.assertIsNone(state)
        self.assertIn(b"Could not open bytecode program", result.stderr)

    def test_instruction_limit_stops_a_polling_program(self):
        # Opcode 6 jumps to its own address while R0 is nonzero.
        program = ldi(0, 1) + ldi(1, 12) + bytes([6, 0, 1])
        result, state, output = self.run_vm(program, limit=100)
        self.assertEqual(result.returncode, 2)
        self.assertEqual(state["status"], "stopped")
        self.assertEqual(state["instructions"], 100)
        self.assertIn("Instruction limit reached", state["error"])
        self.assertEqual(self.vm_output(output, halted=False), b"")

    def test_halt_restarts_the_program_keeping_registers(self):
        # loop() rewrites prog[] and runs it again; REGS are never cleared.
        result, state, output = self.run_vm(bytes([18, 0, 0]), extra=("--halts", "3"))
        self.assert_halted(result, state)
        self.assertEqual(state["halts"], 3)
        self.assertEqual(state["registers"][0], 3)
        self.assertEqual(output, BOOT + (START + HALTED) * 3)

    def test_restart_rewrites_the_program_over_stored_data(self):
        # Run 1 overwrites its own first LDI immediate; run 2 executes the rewritten prog[].
        program = ldi(0, 0x41) + ldi(1, 2) + ldi(2, 0x42) + bytes([2, 2, 1, 20, 0, 0])
        result, state, output = self.run_vm(program, extra=("--halts", "2"))
        self.assert_halted(result, state)
        self.assertEqual(output, BOOT + START + b"A" + HALTED + START + b"A" + HALTED)

    def test_invalid_opcode_is_an_error(self):
        result, state, _ = self.run_vm(bytes([26]))
        self.assertEqual(result.returncode, 1)
        self.assertEqual(state["status"], "error")
        self.assertIn("Invalid opcode 26 at address 0", state["error"])

    def test_sram_is_two_32k_chips_and_out_of_range_reads_zero(self):
        program = (ldi(0, 0x11223344) + ldi(1, 32766) + bytes([2, 0, 1, 1, 2, 1]) +
                   ldi(3, 65534) + bytes([2, 0, 3, 1, 4, 3]) +
                   ldi(5, 65536) + bytes([1, 6, 5]) + bytes([0]))
        result, state, _ = self.run_vm(program)
        self.assert_halted(result, state)
        registers = state["registers"]
        self.assertEqual(registers[2], 0x11223344)  # Spans chip 0 and chip 1.
        self.assertEqual(registers[4], 0x11220000)  # Bytes past 65535 are dropped.
        self.assertEqual(registers[6], 0)

    def test_boot_probe_leaves_its_test_bytes_in_both_chips(self):
        program = b"".join(ldi(0, address) + bytes([1, index + 1, 0])
                           for index, address in enumerate((1024, 16384, 16416, 32768, 49152)))
        result, state, _ = self.run_vm(program + b"\0")
        self.assert_halted(result, state)
        self.assertEqual(state["registers"][1:6], [0x55000000, 0x55000000, 0, 0x55000000, 0x55000000])

    def test_kbhdn_reports_held_ps2_keys(self):
        program = (ldi(1, 0x175) + bytes([24, 0, 1]) + ldi(2, 0x2D) + bytes([24, 3, 2]) +
                   ldi(4, 0x10175) + bytes([24, 5, 4]) + ldi(6, 0x277) + bytes([24, 7, 6]) +
                   bytes([24, 8, 1, 0]))
        result, state, _ = self.run_vm(program, extra=("--key-events", "0:+175,8:-175"))
        self.assert_halted(result, state)
        # Up held, R not held, the code is truncated to 16 bits, Pause (0x277) is
        # never held, and Up was released before the last query.
        self.assertEqual([state["registers"][i] for i in (0, 3, 5, 7, 8)], [1, 0, 1, 0, 0])

    def test_millis_counts_from_power_on(self):
        result, state, _ = self.run_vm(bytes([25, 0, 25, 1, 0]))
        self.assert_halted(result, state)
        first, second = state["registers"][:2]
        self.assertGreaterEqual(first, 2000)  # setup() waits 2000 ms first.
        self.assertLess(first, 60000)
        self.assertGreaterEqual(second, first)

    def test_division_by_zero_matches_avr_libgcc(self):
        program = (ldi(0, 7) + ldi(1, 0) + ldi(2, -7) + ldi(3, -2**31) + ldi(4, -1) +
                   bytes([9, 0, 1, 5, 6, 10, 0, 1, 7, 8, 10, 2, 1, 9, 10,
                          10, 3, 4, 11, 12, 10, 2, 4, 13, 14, 0]))
        result, state, _ = self.run_vm(program)
        self.assert_halted(result, state)
        self.assertEqual(state["registers"][5:15], [
            0xFFFFFFFF, 7,               # 7 / 0 unsigned
            0xFFFFFFFF, 7,               # 7 / 0 signed
            1, 0xFFFFFFF9,               # -7 / 0 signed
            0x80000000, 0,               # INT_MIN / -1
            7, 0,                        # -7 / -1
        ])

    def test_shifts_use_the_count_low_byte_like_avr(self):
        counts = [32, 31, 40, 129, 0x103, 128]
        program = ldi(0, 1) + ldi(1, 0x80000000)
        for index, count in enumerate(counts):
            program += ldi(2 + index, count)
        program += bytes([12, 0, 2, 8,     # 1 << 32 = 0
                          13, 1, 3, 9,     # 0x80000000 >> 31 = 1
                          14, 1, 4, 10,    # SAR by 40 fills with the sign
                          12, 0, 5, 11,    # Counts 129..255 shift 0 times
                          12, 0, 6, 12,    # 0x103 shifts by 3
                          14, 1, 7, 13,    # SAR by 128
                          0])
        result, state, _ = self.run_vm(program)
        self.assert_halted(result, state)
        self.assertEqual(state["registers"][8:14], [0, 1, 0xFFFFFFFF, 1, 8, 0xFFFFFFFF])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", type=Path, default=EXE, help="Path to the compiled VM")
    arguments, unittest_arguments = parser.parse_known_args()
    EXE = arguments.exe.resolve()
    if not EXE.is_file():
        parser.error(f"VM executable does not exist: {EXE}")
    unittest.main(argv=[__file__, *unittest_arguments])
