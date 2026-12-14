"""Small assembler for MPC-328P bytecode, using the firmware's opcodes 0 to 31.

Registers with a fixed job, set by the image's first instructions:
  r10 A, r11 B      scratch; B is overwritten by any pseudo-op with a constant
  r12 T             address for jumps and memory variables, overwritten freely
  r13 C24, r14 MASK, r18 ZERO, r19 ONE, r20 TWO, r21 FOUR   constants
  r22 SP, r23 FP    as the firmware defines

Operands are written destination first. "stb" also overwrites A and B.
"""

import ast
import re

OPCODES = {name: number for number, name in enumerate(
    "HALT LD ST LDI ADD SUB JMPNZ JMPLT MUL DIVMODU DIVMODS JMPLTS SHL SHR SAR AND OR XOR "
    "INC DECR SEROUT MOV SERIN SERAVAIL KBHDN MILLIS CALL RET PUSH POP ENTER LEAVE".split())}
REGISTERS = {f"r{n}": n for n in range(24)} | {
    "A": 10, "B": 11, "T": 12, "C24": 13, "MASK": 14,
    "ZERO": 18, "ONE": 19, "TWO": 20, "FOUR": 21, "SP": 22, "FP": 23}
CONSTANTS = {0: 18, 1: 19, 2: 20, 4: 21, 24: 13, 0xFFFFFF: 14}
A, B, T, C24, MASK, ONE = 10, 11, 12, 13, 14, 19
ALU = {"add": "ADD", "sub": "SUB", "mul": "MUL", "shl": "SHL", "shr": "SHR", "sar": "SAR",
       "and": "AND", "or": "OR", "xor": "XOR"}
DEPTH_BASE = 0xC0  # "gen" writes 0xC0 + k for "register DEP + k".


def name_hash(name):
    value = 0
    for character in name.encode("ascii"):
        value = (value + character) * 0x9E3779B1 & 0xFFFFFFFF
    return value


class Assembler:
    def __init__(self, tables):
        self.tables = tables
        self.image = bytearray()
        self.symbols = {}
        self.registers = dict(REGISTERS)
        self.references = []
        self.names = []
        self.where = ""
        self.held = {}  # Constant expression each scratch register is known to hold.

    def fail(self, message):
        raise SyntaxError(f"{self.where}: {message}")

    def define(self, name, value):
        if name in self.symbols or name in self.registers:
            self.fail(f"{name} is already defined")
        self.symbols[name] = value

    def op(self, name, *operands):
        self.image.extend((OPCODES[name], *operands))
        if name == "CALL":
            self.held.clear()
        elif name in ("DIVMODU", "DIVMODS"):
            self.held.pop(operands[2], None)
            self.held.pop(operands[3], None)
        elif name in ALU.values():
            self.held.pop(operands[2], None)
        elif name not in ("ST", "PUSH", "SEROUT", "JMPNZ", "JMPLT", "JMPLTS") and operands:
            self.held.pop(operands[0], None)

    def scratch(self, register, text):
        """Put a constant in A, B or T, unless it is already there."""
        held = self.held.get(register)
        if held == text:
            return
        value, previous = self.known(text), self.known(held) if held else None
        if None not in (value, previous) and value - previous in CONSTANTS:
            self.op("ADD", register, CONSTANTS[value - previous], register)
        else:
            self.op("LDI", register)
            self.word(text)
        self.held[register] = text

    def word(self, expression):
        self.references.append((len(self.image), expression, self.where))
        self.image.extend(bytes(4))

    def value(self, text):
        """Evaluate a constant expression of numbers, characters and labels."""
        try:
            tree = ast.parse(text, mode="eval")
            for node in ast.walk(tree):
                if isinstance(node, ast.Constant) and isinstance(node.value, str) and len(node.value) == 1:
                    node.value = ord(node.value)
            return eval(compile(tree, "asm", "eval"),
                        {"__builtins__": {}, "H": name_hash}, self.symbols)
        except (NameError, SyntaxError) as error:
            self.fail(f"cannot evaluate {text!r}: {error}")

    def known(self, text):
        try:
            return self.value(text)
        except SyntaxError:
            return None

    def register(self, text):
        if text not in self.registers:
            self.fail(f"register expected, found {text!r}")
        return self.registers[text]

    def load(self, register, text):
        value = self.known(text)
        if value in CONSTANTS:
            self.op("MOV", register, CONSTANTS[value])
        else:
            self.op("LDI", register)
            self.word(text)

    def operand(self, text, scratch=B):
        """A register, or a constant placed in a constant or scratch register."""
        if text in self.registers:
            return self.registers[text]
        value = self.known(text)
        if value in CONSTANTS:
            return CONSTANTS[value]
        self.scratch(scratch, text)
        return scratch

    def jump_less(self, left, right, label, signed):
        left = self.operand(left)
        right = self.operand(right)
        self.scratch(T, label)
        self.op("JMPLTS" if signed else "JMPLT", left, right, T)

    def jump_at_least(self, left, right, label, signed):
        # There is no such jump, so compare with one more or one less.
        if left not in self.registers:
            self.jump_less(right, f"({left})+1", label, signed)
        elif right in self.registers:
            self.op("MOV", B, self.register(left))
            self.op("INC", B)
            self.scratch(T, label)
            self.op("JMPLTS" if signed else "JMPLT", self.register(right), B, T)
        else:
            self.jump_less(f"({right})-1", left, label, signed)

    def line(self, text):
        text = re.match(r"""(?:"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*'|[^;"'])*""", text)[0].strip()
        match = re.match(r"(\w+):\s*", text)
        if match:
            self.define(match[1], len(self.image))
            self.held.clear()
            text = text[match.end():]
        if not text:
            return
        name, _, rest = text.partition(" ")
        rest = rest.strip()
        if name in ("gen", ".sym", ".word", ".byte", ".equ", ".reg", ".var", ".table"):
            operands = rest.split() if name != ".word" and name != ".byte" else rest.split(",")
        else:
            operands = [part.strip() for part in
                        re.findall(r"""(?:"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*'|[^,])+""", rest)]
        handler = getattr(self, "do_" + name.lstrip("."), None)
        if name in ALU:
            target, left, right = operands
            left = self.operand(left)
            self.op(ALU[name], left, self.operand(right), self.register(target))
        elif handler:
            handler(*operands)
        elif name.upper() in OPCODES:
            self.op(name.upper(), *(self.register(operand) for operand in operands))
        else:
            self.fail(f"unknown instruction {name!r}")

    # Data and definitions
    def do_equ(self, name, *expression):
        self.define(name, self.value(" ".join(expression)))

    def do_reg(self, name, register):
        self.registers[name] = self.register(register)

    def do_var(self, name, size="4"):
        self.define(name, self.symbols["VARS"])
        self.symbols["VARS"] += self.value(size)

    def do_word(self, *expressions):
        for expression in expressions:
            self.word(expression.strip())

    def do_byte(self, *expressions):
        self.image.extend(self.value(expression.strip()) for expression in expressions)

    def do_asciz(self, text):
        self.image.extend(ast.literal_eval(text).encode("ascii") + b"\0")

    def do_table(self, name):
        self.image.extend(self.tables[name])

    def do_sym(self, name, kind, parameters, kind_type, value):
        self.image.extend(name_hash(name).to_bytes(4, "big"))
        self.word(f"({kind})<<8|({parameters})")
        self.names.append((len(self.image), name))
        self.image.extend(bytes(4))
        self.word(kind_type)
        self.word(value)

    def do_names(self):
        for offset, name in self.names:
            self.image[offset:offset + 4] = (len(self.image) << 8 | len(name)).to_bytes(4, "big")
            self.image.extend(name.encode("ascii"))
        self.names.clear()

    # Moves and memory
    def do_li(self, register, text):
        self.load(self.register(register), text)

    def do_ldb(self, target, address):
        target = self.register(target)
        self.op("LD", target, self.register(address))
        self.op("SHR", target, C24, target)

    def do_stb(self, source, address):
        source, address = self.register(source), self.register(address)
        if source in (A, B) or address in (A, B):
            self.fail("stb overwrites A and B")
        self.op("LD", A, address)
        self.op("AND", A, MASK, A)
        self.op("SHL", source, C24, B)
        self.op("OR", A, B, A)
        self.op("ST", A, address)

    def do_ldv(self, register, variable):
        self.scratch(T, variable)
        self.op("LD", self.register(register), T)

    def do_stv(self, register, variable):
        self.scratch(T, variable)
        self.op("ST", self.register(register), T)

    def do_push(self, *registers):
        for register in registers:
            self.op("PUSH", self.register(register))

    def do_pop(self, *registers):
        for register in registers:
            self.op("POP", self.register(register))

    def do_ldi_constants(self):
        for value, register in CONSTANTS.items():
            self.op("LDI", register)
            self.image.extend(value.to_bytes(4, "big"))

    def do_divmodu_10(self):
        """r0 = r0 / 10, r4 = r0 % 10, unsigned."""
        self.load(B, "10")
        self.op("DIVMODU", 0, B, 0, 4)

    def do_dec(self, register):
        self.op("DECR", self.register(register))

    # Control flow
    def do_jmp(self, label):
        self.scratch(T, label)
        self.op("JMPNZ", ONE, T)

    def do_jr(self, register):
        self.op("JMPNZ", ONE, self.register(register))

    def do_call(self, label):
        self.scratch(T, label)
        self.op("CALL", T)

    def do_callr(self, register):
        self.op("CALL", self.register(register))

    def do_jz(self, register, label):
        self.jump_less(register, "ONE", label, False)

    def do_jnz(self, register, label):
        self.scratch(T, label)
        self.op("JMPNZ", self.register(register), T)

    def do_beq(self, left, right, label):
        self.op("XOR", self.register(left), self.operand(right), B)
        self.jump_less("B", "ONE", label, False)

    def do_bne(self, left, right, label):
        self.op("XOR", self.register(left), self.operand(right), B)
        self.do_jnz("B", label)

    def do_blt(self, left, right, label):
        self.jump_less(left, right, label, True)

    def do_bltu(self, left, right, label):
        self.jump_less(left, right, label, False)

    def do_bge(self, left, right, label):
        self.jump_at_least(left, right, label, True)

    def do_bgeu(self, left, right, label):
        self.jump_at_least(left, right, label, False)

    # Calls followed by data
    def do_print(self, text):
        self.do_call("print_inline")
        self.do_asciz(text)

    def do_error(self, text):
        self.do_call("error")
        self.do_asciz(text)

    def do_match(self, text):
        self.do_call("match")
        self.do_asciz(text)

    def do_expect(self, character):
        self.do_call("expect_inline")
        self.do_byte(character)

    def do_gen(self, *parts):
        """Emit these instruction bytes into the program being compiled.

        d0, d1 and d2 are the registers at the current expression depth.
        """
        code = []
        for part in parts:
            if part in OPCODES:
                code.append(OPCODES[part])
            elif re.fullmatch(r"d[0-2]", part):
                code.append(DEPTH_BASE + int(part[1]))
            else:
                code.append(self.register(part))
        self.do_call("gen")
        self.image.extend((len(code), *code))

    def assemble(self, paths):
        for path in paths:
            for number, text in enumerate(path.read_text(encoding="ascii").splitlines(), 1):
                self.where = f"{path.name}:{number}"
                try:
                    self.line(text)
                except (TypeError, ValueError, KeyError) as error:
                    self.fail(f"{text.strip()!r}: {error}")
        for offset, expression, self.where in self.references:
            self.image[offset:offset + 4] = (self.value(expression) & 0xFFFFFFFF).to_bytes(4, "big")
        return bytes(self.image)
