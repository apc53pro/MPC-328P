"""Assemble the temporary Vault Run bytecode image for the MPC-328P sketch."""

from pathlib import Path


SRAM_SIZE = 1024
MAZE = (
    "########",
    "#S.#..K#",
    "#..#.#.#",
    "#.#..#.#",
    "#...##.#",
    "###.#..#",
    "#...E..#",
    "########",
)
WIDTH = len(MAZE[0])
CONTROLS = (
    (0x175, -WIDTH),  # Up
    (0x172, WIDTH),   # Down
    (0x16B, -1),      # Left
    (0x174, 1),       # Right
    (0x02D, None),    # R
)
RESTART_MASK = 1 << (len(CONTROLS) - 1)

OPCODES = {
    "LD": 1, "LDI": 3, "ADD": 4, "SUB": 5, "JMPNZ": 6, "DIVMODU": 9,
    "SHR": 13, "AND": 15, "OR": 16, "XOR": 17, "INC": 18, "DEC": 19,
    "SEROUT": 20, "MOV": 21, "SERIN": 22, "KBHDN": 24,
}
(
    ONE, ZERO, POSITION, HAS_KEY, WON, PREVIOUS_KEYS, POINTER, VALUE,
    KEYS, MASK, TEST, TILE, NEXT_POSITION, COLUMN, BRANCH, RETURN_ADDRESS,
    BYTE_SHIFT, WORD_SIZE, KEY_END, MAP_END, MOVES, REMAINDER, DIVISOR, LEADING,
) = range(24)


class Program:
    def __init__(self):
        self.image = bytearray()
        self.labels = {}
        self.references = []

    def mark(self, label):
        self.labels[label] = len(self.image)

    def emit(self, operation, *operands):
        self.image.extend((OPCODES[operation], *operands))

    def word(self, value):
        self.image.extend((value & 0xFFFFFFFF).to_bytes(4, "big"))

    def load(self, register, value):
        self.emit("LDI", register)
        if isinstance(value, str):
            self.references.append((len(self.image), value))
            value = 0
        self.word(value)

    def branch(self, condition, label):
        self.load(BRANCH, label)
        self.emit("JMPNZ", condition, BRANCH)

    def jump(self, label):
        self.branch(ONE, label)

    def read_char(self, destination, address):
        self.emit("LD", destination, address)
        self.emit("SHR", destination, BYTE_SHIFT, destination)

    def print_text(self, label, continuation):
        self.load(POINTER, label)
        self.load(RETURN_ADDRESS, continuation)
        self.jump("print_text")

    def newline(self):
        for char in b"\r\n":
            self.load(VALUE, char)
            self.emit("SEROUT", VALUE)

    def finish(self):
        for offset, label in self.references:
            self.image[offset:offset + 4] = self.labels[label].to_bytes(4, "big")
        if len(self.image) > SRAM_SIZE:
            raise ValueError(f"Vault Run needs {len(self.image)} bytes of simulated SRAM")
        return self.image


def emit_keyboard(program):
    program.mark("poll")
    program.load(POINTER, "scan_codes")
    program.emit("MOV", KEYS, ZERO)
    program.emit("MOV", MASK, ONE)
    program.mark("scan")
    program.emit("LD", VALUE, POINTER)
    program.emit("KBHDN", TEST, VALUE)
    # Expand 0 or 1 into an all-zero or all-one word and keep this key's bit.
    program.emit("SUB", ZERO, TEST, TEST)
    program.emit("AND", TEST, MASK, TEST)
    program.emit("OR", TEST, KEYS, KEYS)
    program.emit("ADD", POINTER, WORD_SIZE, POINTER)
    program.emit("ADD", MASK, MASK, MASK)
    program.emit("XOR", POINTER, KEY_END, TEST)
    program.branch(TEST, "scan")

    # Only newly pressed keys act. Check R before selecting an arrow.
    program.emit("XOR", KEYS, PREVIOUS_KEYS, TEST)
    program.emit("AND", KEYS, TEST, TEST)
    program.emit("MOV", PREVIOUS_KEYS, KEYS)
    program.branch(TEST, "new_press")
    program.emit("SERIN", VALUE)
    program.load(KEYS, ord("?"))
    program.emit("XOR", VALUE, KEYS, TEST)
    program.branch(TEST, "poll")
    program.jump("render")

    program.mark("new_press")
    program.load(VALUE, RESTART_MASK)
    program.emit("AND", TEST, VALUE, KEYS)
    program.branch(KEYS, "reset")
    program.branch(WON, "poll")
    program.emit("MOV", POINTER, KEY_END)
    program.mark("direction")
    program.emit("AND", TEST, ONE, KEYS)
    program.branch(KEYS, "walk")
    program.emit("SHR", TEST, ONE, TEST)
    program.emit("ADD", POINTER, WORD_SIZE, POINTER)
    program.jump("direction")


def emit_movement(program):
    program.mark("walk")
    program.emit("LD", VALUE, POINTER)
    program.emit("ADD", POSITION, VALUE, NEXT_POSITION)
    program.read_char(TILE, NEXT_POSITION)
    program.load(VALUE, ord("#"))
    program.emit("XOR", TILE, VALUE, TEST)
    program.branch(TEST, "check_exit")
    program.jump("poll")

    program.mark("check_exit")
    program.load(VALUE, ord("E"))
    program.emit("XOR", TILE, VALUE, TEST)
    program.branch(TEST, "move")
    program.branch(HAS_KEY, "unlock")
    program.print_text("locked_message", "poll")
    program.mark("unlock")
    program.emit("MOV", WON, ONE)

    program.mark("move")
    program.emit("MOV", POSITION, NEXT_POSITION)
    program.emit("INC", MOVES)
    program.load(VALUE, ord("K"))
    program.emit("XOR", TILE, VALUE, TEST)
    program.branch(TEST, "render")
    program.branch(HAS_KEY, "render")
    program.emit("MOV", HAS_KEY, ONE)
    program.print_text("key_message", "render")


def emit_board(program):
    program.mark("render")
    program.load(POINTER, "map")
    program.mark("row")
    program.load(COLUMN, WIDTH)
    program.mark("draw_tile")
    program.read_char(TILE, POINTER)
    program.emit("XOR", POINTER, POSITION, TEST)
    program.branch(TEST, "check_key_tile")
    program.load(TILE, ord("@"))
    program.jump("draw_char")
    program.mark("check_key_tile")
    program.branch(HAS_KEY, "hide_key")
    program.jump("draw_char")
    program.mark("hide_key")
    program.load(VALUE, ord("K"))
    program.emit("XOR", TILE, VALUE, TEST)
    program.branch(TEST, "draw_char")
    program.load(TILE, ord("."))
    program.mark("draw_char")
    program.emit("SEROUT", TILE)
    program.emit("INC", POINTER)
    program.emit("DEC", COLUMN)
    program.branch(COLUMN, "draw_tile")
    program.newline()
    program.emit("XOR", POINTER, MAP_END, TEST)
    program.branch(TEST, "row")
    program.branch(WON, "victory")
    program.jump("poll")


def emit_output(program):
    program.mark("victory")
    program.print_text("win_message", "move_count")
    program.mark("move_count")
    program.emit("MOV", REMAINDER, MOVES)
    program.emit("MOV", LEADING, ZERO)
    program.load(DIVISOR, 1_000_000_000)
    program.load(COLUMN, 10)
    program.load(MASK, ord("0"))
    program.mark("digit")
    program.emit("DIVMODU", REMAINDER, DIVISOR, VALUE, REMAINDER)
    program.branch(VALUE, "draw_digit")
    program.branch(LEADING, "draw_digit")
    program.emit("XOR", ONE, DIVISOR, TEST)
    program.branch(TEST, "next_digit")
    program.mark("draw_digit")
    program.emit("MOV", LEADING, ONE)
    program.emit("ADD", VALUE, MASK, VALUE)
    program.emit("SEROUT", VALUE)
    program.mark("next_digit")
    program.emit("DIVMODU", DIVISOR, COLUMN, DIVISOR, TEST)
    program.branch(DIVISOR, "digit")
    program.newline()
    program.jump("poll")

    program.mark("print_text")
    program.read_char(VALUE, POINTER)
    program.branch(VALUE, "text_char")
    program.emit("JMPNZ", ONE, RETURN_ADDRESS)
    program.mark("text_char")
    program.emit("SEROUT", VALUE)
    program.emit("INC", POINTER)
    program.jump("print_text")


def assemble():
    program = Program()
    program.load(ONE, 1)
    program.load(ZERO, 0)
    program.load(BYTE_SHIFT, 24)
    program.load(WORD_SIZE, 4)
    program.load(KEY_END, "steps")
    program.load(MAP_END, "map_end")
    program.emit("MOV", PREVIOUS_KEYS, ZERO)
    program.print_text("intro", "reset")

    program.mark("reset")
    program.load(POSITION, "start")
    for register in (HAS_KEY, WON, MOVES):
        program.emit("MOV", register, ZERO)
    program.jump("render")

    emit_keyboard(program)
    emit_movement(program)
    emit_board(program)
    emit_output(program)

    program.mark("scan_codes")
    for code, _ in CONTROLS:
        program.word(code)
    program.mark("steps")
    for _, step in CONTROLS[:-1]:
        program.word(step)

    program.mark("map")
    for row in MAZE:
        for tile in row:
            if tile == "S":
                program.mark("start")
                tile = "."
            program.image.append(ord(tile))
    program.mark("map_end")

    for label, message in (
        ("intro", b"VAULT RUN\r\nArrows move. R restarts. Find K, then E.\r\n"),
        ("locked_message", b"Locked. Find K.\r\n"),
        ("key_message", b"Key collected.\r\n"),
        ("win_message", b"Vault open! Moves: "),
    ):
        program.mark(label)
        program.image.extend(message + b"\0")
    # A byte read uses LD, which fetches four bytes even at the last terminator.
    program.image.extend(b"\0" * 3)
    return program.finish()


def main():
    image = assemble()
    lines = [f"// Vault Run, {len(image)} bytes. Generated by build_keyboard_maze.py."]
    for offset in range(0, len(image), 16):
        lines.append("    " + ", ".join(f"0x{byte:02X}" for byte in image[offset:offset + 16]) + ",")
    output = Path(__file__).with_name("keyboard_maze_image.h")
    output.write_text("\n".join(lines) + "\n", encoding="ascii", newline="\n")
    print(f"Wrote {len(image)} bytes to {output.name}")


if __name__ == "__main__":
    main()
