"""Assemble the PS/2 expression evaluator for the MPC-328P.

The edited line is evaluated on Enter. The SRAM stack holds up to ten pending
values, each with a signed numerator and a positive denominator.
"""

from pathlib import Path


STACK_END = 1200
STACK_BASE = STACK_END - 10 * 8
# A finite decimal with denominator at most 2**31 needs at most 31 places.
FRACTION_END = STACK_BASE - 3  # LD and ST also touch three trailing bytes.
FRACTION_BASE = FRACTION_END - 31
# The binary operators use bit 2 to distinguish the higher precedence pair.
OPEN, PLUS, MINUS, TIMES, DIVIDE, CLOSE, DOT = 1, 2, 3, 4, 5, 8, 10
(
    ONE, ZERO, TOKEN, NUM, DEN, OPS, SP, MODE, SIGN, FOUR, FRACTION_PTR,
    PTR, TEMP, WORK, TARGET, A, B, C, D, OUT, RETURN, RESET, INPUT, ERROR,
) = range(24)

OPCODE = {
    "ld": 1, "st": 2, "ldi": 3, "add": 4, "sub": 5, "jnz": 6, "lt": 7,
    "mul": 8, "div": 9, "slt": 11, "shl": 12, "shr": 13,
    "and": 15, "or": 16, "xor": 17, "inc": 18, "dec": 19,
    "out": 20, "mov": 21, "rational": 26, "kbline": 27,
}
HOT = {"reset": RESET, "input": INPUT, "error": ERROR}
CONSTANTS = {0: ZERO, 1: ONE, 4: FOUR}


class Program:
    def __init__(self):
        self.image = bytearray()
        self.labels = {}
        self.references = []

    def mark(self, label):
        self.labels[label] = len(self.image)

    def op(self, instruction, *operands):
        self.image.extend((OPCODE[instruction], *operands))

    def load(self, register, value):
        self.op("ldi", register)
        if isinstance(value, str):
            self.references.append((len(self.image), value))
            value = 0
        self.image.extend((value & 0xFFFFFFFF).to_bytes(4, "big"))

    def branch(self, label, condition=ONE):
        self.op("jnz", condition, self.address(label))

    def less(self, left, right, label, signed=False):
        self.op("slt" if signed else "lt", left, right, self.address(label))

    def address(self, label):
        if label not in HOT:
            self.load(TARGET, label)
        return HOT.get(label, TARGET)

    def compare(self, register, constant, different):
        rhs = CONSTANTS.get(constant, TEMP)
        if rhs == TEMP:
            self.load(TEMP, constant)
        self.op("xor", register, rhs, TEMP)
        self.branch(different, TEMP)

    def char(self, character):
        self.load(OUT, ord(character))
        self.op("out", OUT)

    def rational(self, operation, left_num, left_den=ONE):
        self.op("rational", operation, left_num, left_den, NUM, DEN, TEMP)
        self.branch("error", TEMP)

    def finish(self):
        for offset, label in self.references:
            self.image[offset:offset + 4] = self.labels[label].to_bytes(4, "big")
        return self.image


def read_token(p):
    p.mark("input")
    p.op("ld", TOKEN, PTR)
    p.op("inc", PTR)
    p.op("shr", TOKEN, RETURN, TOKEN)
    p.load(TEMP, ord(" "))
    p.op("xor", TOKEN, TEMP, TEMP)
    p.less(TEMP, ONE, "input")
    p.load(TEMP, ord("0"))
    p.less(TOKEN, TEMP, "translate")
    p.op("sub", TOKEN, TEMP, A)
    p.branch("digit")
    p.mark("translate")
    p.less(TOKEN, ONE, "operator")
    p.load(TEMP, ord("("))
    p.op("sub", TOKEN, TEMP, TOKEN)
    p.load(A, "operator_tokens")
    p.op("add", A, TOKEN, A)
    p.op("ld", TOKEN, A)
    p.op("shr", TOKEN, RETURN, TOKEN)
    p.branch("operator")


def parser(p):
    p.mark("digit")
    p.less(ONE, MODE, "error")
    p.branch("fraction_digit", FRACTION_PTR)
    # RATIONAL with operation zero appends a signed digit to the whole part.
    p.op("mul", A, SIGN, A)
    p.rational(ZERO, A)
    p.branch("record_digit")
    p.mark("fraction_digit")
    p.load(B, FRACTION_END)
    p.less(FRACTION_PTR, B, "store_digit")
    p.branch("error", A)  # Additional zeros leave the value unchanged.
    p.branch("record_digit")
    p.mark("store_digit")
    p.load(B, 24)
    p.op("shl", A, B, A)
    p.op("st", A, FRACTION_PTR)
    p.op("inc", FRACTION_PTR)
    p.mark("record_digit")
    p.op("mov", MODE, ONE)
    p.branch("input")

    p.mark("operator")
    p.compare(TOKEN, DOT, "non_decimal")
    p.less(ONE, MODE, "error")
    p.branch("error", FRACTION_PTR)
    p.load(FRACTION_PTR, FRACTION_BASE)
    p.branch("input")
    p.mark("non_decimal")
    p.compare(TOKEN, OPEN, "binary_or_end")
    p.branch("error", MODE)
    p.branch("error", FRACTION_PTR)
    p.op("mov", NUM, SIGN)
    p.branch("push")
    p.mark("binary_or_end")
    p.branch("complete_value", MODE)
    p.branch("error", FRACTION_PTR)
    p.load(TEMP, PLUS)
    p.op("xor", TOKEN, TEMP, TEMP)
    p.less(TEMP, ONE, "input")
    p.compare(TOKEN, MINUS, "error")
    p.op("sub", ZERO, SIGN, SIGN)
    p.branch("input")

    p.mark("complete_value")
    p.branch("prepare_fraction", FRACTION_PTR)
    p.branch("reduce")
    p.mark("prepare_fraction")
    p.op("mov", WORK, NUM)
    p.op("mov", NUM, ZERO)
    p.load(B, FRACTION_BASE)
    p.load(C, 24)
    p.mark("fraction_value")
    p.less(B, FRACTION_PTR, "read_fraction_digit")
    p.op("mov", FRACTION_PTR, ZERO)
    p.load(A, PLUS)
    p.rational(A, WORK)
    p.branch("reduce")
    p.mark("read_fraction_digit")
    # Prepending from right to left reduces each exact suffix as it is formed.
    p.op("dec", FRACTION_PTR)
    p.op("ld", A, FRACTION_PTR)
    p.op("shr", A, C, A)
    p.op("mul", A, SIGN, A)
    p.rational(ONE, A)
    p.branch("fraction_value")

    p.mark("push")
    p.load(TEMP, STACK_END)
    p.less(SP, TEMP, "push_value")
    p.branch("error")
    p.mark("push_value")
    p.op("st", NUM, SP)
    p.op("add", SP, FOUR, SP)
    p.op("st", DEN, SP)
    p.op("add", SP, FOUR, SP)
    # Push the operator onto a parallel stack of three-bit register fields.
    p.load(TEMP, 3)
    p.op("shl", OPS, TEMP, OPS)
    p.op("or", OPS, TOKEN, OPS)
    p.branch("atom_start")

    p.mark("reduce")
    p.load(TEMP, 7)
    p.op("and", OPS, TEMP, WORK)
    p.load(TEMP, 2)
    p.less(WORK, TEMP, "reduced")
    p.op("and", TOKEN, FOUR, A)
    p.op("and", WORK, FOUR, B)
    p.less(B, A, "reduced")
    p.branch("pop")

    p.mark("reduced")
    p.branch("not_enter", TOKEN)
    p.branch("error", OPS)
    p.branch("answer")
    p.mark("not_enter")
    p.load(TEMP, CLOSE)
    p.less(TOKEN, TEMP, "push")
    p.less(WORK, ONE, "error")
    p.mark("pop")
    p.load(TEMP, 3)
    p.op("shr", OPS, TEMP, OPS)
    p.op("sub", SP, FOUR, SP)
    p.op("ld", B, SP)
    p.op("sub", SP, FOUR, SP)
    p.op("ld", A, SP)
    p.less(ONE, WORK, "calculate")
    # The opening marker holds the unary sign of the parenthesized value.
    p.load(WORK, TIMES)
    p.rational(WORK, A, B)
    p.op("mov", MODE, TOKEN)
    p.branch("input")
    p.mark("calculate")
    p.rational(WORK, A, B)
    p.branch("reduce")


def output(p):
    p.mark("answer")
    p.char("=")
    p.less(NUM, ZERO, "negative", signed=True)
    p.branch("display")
    p.mark("negative")
    p.char("-")
    p.op("sub", ZERO, NUM, NUM)
    p.mark("display")
    p.op("mov", A, NUM)
    p.load(RETURN, "fraction")
    p.branch("integer")
    p.mark("fraction")
    p.less(ONE, DEN, "print_den")
    p.branch("reset")
    p.mark("print_den")
    p.char("/")
    p.op("mov", A, DEN)
    p.op("mov", RETURN, RESET)
    p.mark("integer")
    # All pending values have been consumed, so the stack can hold the digits.
    p.load(B, STACK_BASE)
    p.op("mov", PTR, B)
    p.load(D, 10)
    p.load(TEMP, 48)
    p.mark("digits")
    p.op("div", A, D, A, OUT)
    p.op("add", OUT, TEMP, OUT)
    p.op("st", OUT, PTR)
    p.op("add", PTR, FOUR, PTR)
    p.branch("digits", A)
    p.mark("print_digit")
    p.op("sub", PTR, FOUR, PTR)
    p.op("ld", OUT, PTR)
    p.op("out", OUT)
    p.less(B, PTR, "print_digit")
    p.op("jnz", ONE, RETURN)

    p.mark("error")
    p.char("?")
    p.branch("reset")


def assemble():
    p = Program()
    for register, value in (
        (ONE, 1), (FOUR, 4),
        (INPUT, "input"), (RESET, "reset"), (ERROR, "error"),
    ):
        p.load(register, value)
    p.mark("reset")
    p.char("\r")
    p.char("\n")
    p.load(PTR, "line_buffer")
    p.load(A, "line_capacity")
    p.op("kbline", OUT, PTR, A)
    p.load(RETURN, 24)
    p.load(SP, STACK_BASE)
    p.op("mov", OPS, ZERO)
    p.mark("atom_start")
    for dest, source in ((NUM, ZERO), (DEN, ONE), (MODE, ZERO), (SIGN, ONE), (FRACTION_PTR, ZERO)):
        p.op("mov", dest, source)
    read_token(p)
    parser(p)
    output(p)

    p.mark("operator_tokens")
    p.image.extend((OPEN, CLOSE, TIMES, PLUS, DOT, MINUS, DOT, DIVIDE))
    p.mark("line_buffer")
    p.labels["line_capacity"] = FRACTION_BASE - len(p.image)
    return p, p.finish()


def main():
    _, image = assemble()
    line_chars = FRACTION_BASE - len(image) - 1
    if line_chars < 1:
        raise ValueError(f"Calculator image leaves no room for a line below {FRACTION_BASE}")
    lines = [f"// Keyboard calculator, {len(image)} bytes. Generated by build_keyboard_calculator.py."]
    for offset in range(0, len(image), 16):
        row = ", ".join(f"0x{byte:02X}" for byte in image[offset:offset + 16])
        lines.append(f"    {row},")
    output_file = Path(__file__).with_name("keyboard_calculator_image.h")
    output_file.write_text("\n".join(lines) + "\n", encoding="ascii", newline="\n")
    print(f"Wrote {len(image)} bytes to {output_file.name}, with room for a {line_chars}-character line")


if __name__ == "__main__":
    main()
