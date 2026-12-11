"""Exercise the Starship demo as real VM bytecode through its serial port."""

import argparse
import json
from pathlib import Path
import re
import subprocess
import tempfile
import unittest


MODEL = Path(__file__).resolve().parents[1]
EXE = MODEL / "build" / "vm.exe"
PROGRAM = MODEL / "examples" / "serial_starship.bin"


def scan_values(text):
    """Return complete status reports, allowing spaces, newlines, and separators."""
    fields = ("Sector", "Hull", "Energy", "Enemy", "Kills")
    pattern = r"\s*(?:[|,;]\s*)?".join(
        rf"{name}\s*[:=]?\s*(\d+)" for name in fields
    )
    return [tuple(map(int, values)) for values in re.findall(pattern, text, re.IGNORECASE)]


class SerialStarshipTests(unittest.TestCase):
    def run_demo(self, commands, limit=200000, halted=True):
        self.assertLessEqual(len(commands), 63, "Test input must fit the MCU RX ring")
        with tempfile.TemporaryDirectory(prefix="mpc328p_starship_") as directory:
            output_file = Path(directory) / "serial.bin"
            state_file = Path(directory) / "state.json"
            result = subprocess.run(
                [str(EXE), str(PROGRAM), "--headless", "--input-hex", commands.hex(),
                 "--output-file", str(output_file), "--state-file", str(state_file),
                 "--max-instructions", str(limit)],
                capture_output=True, timeout=30, check=False,
            )
            self.assertTrue(state_file.exists(), result.stderr.decode(errors="replace"))
            state = json.loads(state_file.read_text())
            output = output_file.read_bytes()
        self.assertEqual(result.returncode, 0 if halted else 2,
                         result.stderr.decode(errors="replace"))
        self.assertEqual(state["status"], "halted" if halted else "stopped")
        self.assertEqual(state["serial"]["rx_received"], len(commands))
        self.assertEqual(state["serial"]["rx_dropped"], 0)
        self.assertEqual(state["serial"]["tx_transmitted"], len(output))
        self.assertEqual(state["serial"]["framing_errors"], 0)
        self.assertIn("STARSHIP", output.decode("ascii").upper())
        return output.decode("ascii"), state

    def test_scan_reports_the_initial_ship(self):
        self.assertGreater(PROGRAM.stat().st_size, 0)
        self.assertLessEqual(PROGRAM.stat().st_size, 65536)
        text, _ = self.run_demo(b"sq")
        self.assertIn((1, 100, 100, 60, 0), scan_values(text))

    def test_combat_clear_and_jump_update_the_ship(self):
        text, _ = self.run_demo(b"fffsjsnsq")
        reports = scan_values(text)
        self.assertIn((1, 80, 70, 0, 1), reports)
        self.assertIn((2, 80, 100, 60, 1), reports)
        self.assertEqual(reports[-1], (1, 100, 100, 60, 0))

    def test_repair_caps_hull_and_live_enemy_blocks_jump(self):
        text, _ = self.run_demo(b"frsjsq")
        reports = scan_values(text)
        self.assertGreaterEqual(len(reports), 2)
        self.assertEqual(reports[-2:], [(1, 100, 75, 40, 0)] * 2)

    def test_case_line_endings_and_unknown_commands(self):
        text, _ = self.run_demo(b" F\r\n\tR\r\nx? S\r\nQ\r\n")
        self.assertIn((1, 100, 75, 40, 0), scan_values(text))
        self.assertEqual(text.count("Unknown command. Press h for help."), 1)
        self.assertIn("Mission ended.\r\n", text)

    def test_waiting_for_rx_does_not_generate_fake_commands(self):
        text, state = self.run_demo(b"", limit=20000, halted=False)
        self.assertEqual(state["instructions"], 20000)
        self.assertIn("Instruction limit reached", state["error"])
        self.assertNotRegex(text.lower(), r"unknown|unrecognized")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", type=Path, default=EXE)
    parser.add_argument("--program", type=Path, default=PROGRAM)
    arguments, unittest_arguments = parser.parse_known_args()
    EXE = arguments.exe.resolve()
    PROGRAM = arguments.program.resolve()
    for path in (EXE, PROGRAM):
        if not path.is_file():
            parser.error(f"File does not exist: {path}")
    unittest.main(argv=[__file__, *unittest_arguments])
