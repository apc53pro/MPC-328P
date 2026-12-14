"""Build the real firmware sketch for the PC and run the C compiler on it."""

from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest


TESTS = Path(__file__).resolve().parent
MODEL = TESTS.parent
FIRMWARE = MODEL.parent / "MPC-328P_Firmware"
GCC = Path(shutil.which("gcc") or r"C:\msys64\mingw64\bin\gcc.exe")


class FirmwareTests(unittest.TestCase):
    def test_bursts_and_a_c_program(self):
        with tempfile.TemporaryDirectory(prefix="mpc328p_firmware_") as directory:
            directory = Path(directory)
            keyboard, exe, keys = directory / "ps2.o", directory / "firmware.exe", directory / "keys.txt"
            subprocess.run([str(GCC), "-O1", "-c", str(MODEL / "ps2_sim.c"), "-o", str(keyboard)], check=True)
            subprocess.run([str(GCC.with_name("g++.exe")), "-std=gnu++17", "-O1", "-w", "-fpermissive", "-static",
                            "-I", str(TESTS / "firmware_on_pc"), "-I", str(FIRMWARE),
                            str(TESTS / "firmware_on_pc" / "main.cpp"), str(keyboard), "-o", str(exe)], check=True)
            keys.write_bytes(
                b"10 int fib(int n) { if (n < 2) return n; return fib(n - 1) + fib(n - 2); }\n"
                b"20 char s[] = \"ok\";\n"
                b"30 int main() { char b[3]; b[0] = s[0]; b[1] = s[1] b[2] = 0; puts(b);\n"
                b"40 putnum(fib(12)); }\n"
                b"run\n"
                b"30 int main() { char b[3]; b[0] = s[0]; b[1] = s[1]; b[2] = 0; puts(b);\n"
                b"run\nlist 20\nrun\n")
            result = subprocess.run([str(exe), str(keys), "2"], capture_output=True, timeout=120, check=False)
        self.assertEqual(result.returncode, 0, result.stderr.decode()[-300:] + result.stdout.decode()[-300:])
        output = result.stdout.replace(b"\r\n", b"\n").decode("ascii")
        self.assertIn("> run\nline 30: ';' expected\n> 30 int main()", output)
        self.assertIn("> run\nok\n144\nHALTED\n\nSTARTING VM\n\nMPC C\n> list 20\n20 char s[] = \"ok\";\n> run\n", output)
        self.assertTrue(output.endswith("> run\nok\n144\nHALTED\n"), output[-300:])


if __name__ == "__main__":
    unittest.main(verbosity=2)
