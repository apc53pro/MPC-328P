"""Check the model's stack instructions (opcodes 26 to 31) against the firmware's behavior."""

import sys
import unittest

import test_vm_serial
from test_vm_serial import ldi

CALL, RET, PUSH, POP, ENTER, LEAVE = range(26, 32)
LD, SP, FP = 1, 22, 23


class VmStackTests(unittest.TestCase):
    setUp = test_vm_serial.VmSerialTests.setUp
    run_vm = test_vm_serial.VmSerialTests.run_vm
    assert_halted = test_vm_serial.VmSerialTests.assert_halted

    def registers(self, program):
        result, state, _ = self.run_vm(program)
        self.assert_halted(result, state)
        return state["registers"]

    def test_push_and_pop_are_last_in_first_out(self):
        registers = self.registers(
            ldi(SP, 0x10000) + ldi(0, 0x11223344) + ldi(1, 0xFFFFFFFE)
            + bytes([PUSH, 0, PUSH, 1, POP, 2, POP, 3, 0]))
        self.assertEqual(registers[2:4], [0xFFFFFFFE, 0x11223344])
        self.assertEqual(registers[SP], 0x10000)

    def test_push_stores_big_endian_below_the_stack_pointer(self):
        registers = self.registers(
            ldi(SP, 0x9004) + ldi(0, 0x11223344) + ldi(1, 0x9001)
            + bytes([PUSH, 0, LD, 2, 1, 0]))
        self.assertEqual(registers[SP], 0x9000)
        self.assertEqual(registers[2] >> 8, 0x223344)

    def test_nested_calls_across_cache_windows_return_after_the_call(self):
        program = bytearray(700)
        main = ldi(SP, 0x10000) + ldi(1, 300) + bytes([CALL, 1, 18, 5, 0])
        outer = ldi(2, 600) + bytes([CALL, 2, 18, 4, RET])
        program[:len(main)] = main
        program[300:300 + len(outer)] = outer
        program[600:603] = bytes([18, 3, RET])
        registers = self.registers(bytes(program))
        self.assertEqual(registers[3:6], [1, 1, 1])
        self.assertEqual(registers[SP], 0x10000)

    def test_enter_and_leave_make_and_remove_a_frame(self):
        registers = self.registers(
            ldi(SP, 0x10000) + ldi(FP, 0x1234) + ldi(0, 20)
            + bytes([ENTER, 0, 21, 1, SP, 21, 2, FP, LEAVE, 0]))
        self.assertEqual(registers[1:3], [0xFFFC - 20, 0xFFFC])
        self.assertEqual((registers[SP], registers[FP]), (0x10000, 0x1234))


if __name__ == "__main__":
    if "--exe" in sys.argv:
        position = sys.argv.index("--exe")
        test_vm_serial.EXE = test_vm_serial.Path(sys.argv[position + 1]).resolve()
        del sys.argv[position:position + 2]
    unittest.main(verbosity=2)
