"""Type programs into the on-board C compiler, running in the desktop model."""

from pathlib import Path
import json
import random
import shutil
import subprocess
import sys
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
EXE = ROOT / "CPP_MODEL" / "build" / "vm.exe"
GCC = shutil.which("gcc") or r"C:\msys64\mingw64\bin\gcc.exe"
sys.dont_write_bytecode = True  # no __pycache__ in the sketch folder
sys.path.insert(0, str(ROOT / "MPC-328P_Firmware"))
import build_c_compiler  # noqa: E402

IMAGE, SYMBOLS = build_c_compiler.build()
START = b"\nSTARTING VM\n\r\nMPC C\r\n"
HALTED = b"\nHALTED\n"
CTRL_C = "\x03"

GCC_PRELUDE = """
#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
#include <io.h>
static void putnum(int n) { printf("%d", n); }
"""


class Machine(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory(prefix="mpc328p_c_")
        self.addCleanup(temporary.cleanup)
        self.directory = Path(temporary.name)

    def vm(self, *options, image=IMAGE, limit=400_000_000):
        program, output, state = (self.directory / name for name in ("c.bin", "out.bin", "state.json"))
        program.write_bytes(image)
        subprocess.run(
            [str(EXE), str(program), "--headless", "--baud", "2000000", "--output-file", str(output),
             "--state-file", str(state), "--max-instructions", str(limit), *options],
            capture_output=True, timeout=120, check=False)
        self.state = json.loads(state.read_text())
        self.assertEqual(self.state["error"], "", output.read_bytes()[-600:])
        _, found, text = output.read_bytes().partition(START)
        self.assertTrue(found, output.read_bytes()[:300])
        return text

    def until_limit(self, limit, *options):
        """Everything sent by the time the instruction limit stops the model."""
        program, output = self.directory / "c.bin", self.directory / "limit.bin"
        program.write_bytes(IMAGE)
        subprocess.run([str(EXE), str(program), "--headless", "--baud", "2000000", "--halts", "0",
                        "--max-instructions", str(limit), "--output-file", str(output), *options],
                       capture_output=True, timeout=120, check=False)
        return output.read_bytes()

    def type(self, text, halts=1, **options):
        """Type text at the prompt; return what appears until the given number of HALTs."""
        keys = self.directory / "keys.txt"
        keys.write_bytes(text.encode("ascii"))
        output = self.vm("--type-file", str(keys), "--halts", str(halts), **options)
        return output.replace(b"\r\n", b"\n").decode("ascii")

    def edit(self, text, **options):
        """Type text, then Ctrl+C at the prompt to end."""
        output = self.type(text + CTRL_C, **options)
        self.assertTrue(output.endswith("> \nHALTED\n"), output[-300:])
        return output[:-len("> \nHALTED\n")]

    def listing(self, text, **options):
        return self.edit(text + "list\n", **options).rpartition("> list\n")[2]

    @staticmethod
    def numbered(source):
        """Number the lines by tens, breaking long ones after a ; { } or comma."""
        lines = []
        for line in source.strip("\n").split("\n"):
            line = line.strip()
            while len(line) > 88:
                end = max(line.rfind(mark, 0, 88) for mark in ("; ", "{ ", "} ", ", "))
                if end < 0:
                    break
                lines.append(line[:end + 1])
                line = line[end + 1:].strip()
            if line:
                lines.append(line)
        return "".join(f"{10 * number} {line}\n" for number, line in enumerate(lines, 1))

    def run_c(self, source, typed="", **options):
        # After a compile error the Ctrl+C ends the run.
        output = self.type(self.numbered(source) + "run\n" + typed + CTRL_C, **options)
        _, _, output = output.partition("> run\n")
        self.assertTrue(output.endswith("\nHALTED\n"), output[-300:])
        return output[:-len("\nHALTED\n")]

    def error(self, source):
        return self.edit(self.numbered(source) + "run\n").rpartition("> run\n")[2].strip("\n")

    def body(self, statements, before=""):
        return self.run_c(f"{before}\nint main() {{\n{statements}\n}}")


class EditorTests(Machine):
    def test_lines_are_kept_in_order_replaced_and_deleted(self):
        self.assertEqual(
            self.listing("30 c\n10 a\n20 bbbbbbbb\n20 b\n40 d\n30\n5  first\n10 longer than before\n"),
            "5  first\n10 longer than before\n20 b\n40 d\n")

    def test_every_change_of_length_keeps_the_neighbours(self):
        typed = "10 before\n30 after it\n"
        for length in (1, 2, 3, 4, 5, 9, 8, 6, 3, 1, 40, 2):
            typed += f"20 {'x' * length}\n"
        self.assertEqual(self.listing(typed), "10 before\n20 xx\n30 after it\n")

    def test_list_ranges(self):
        lines = "10 a\n20 b\n30 c\n40 d\n"
        output = self.edit(lines + "list 20\nlist 20-30\nlist 25-\nlist 99\n")
        self.assertEqual(output.partition("> list 20\n")[2],
                         "20 b\n> list 20-30\n20 b\n30 c\n> list 25-\n30 c\n40 d\n> list 99\n")

    def test_backspace_and_escape_while_typing(self):
        self.assertEqual(self.listing("10 abd\b\bcd\n20 nothing\x1b30 e\n"), "10 acd\n30 e\n")

    def test_edit_brings_the_line_back(self):
        output = self.edit("10 putchar(1);\nedit 10\n\b\b\b2);\nlist\nedit 11\n")
        self.assertIn("> edit 10\n> 10 putchar(1);", output)
        self.assertTrue(output.endswith("> list\n10 putchar(2);\n> edit 11\nNo such line\n"), output)

    def test_renum(self):
        self.assertEqual(self.listing("1 a\n2 b\n77 c\nrenum\n"), "10 a\n20 b\n30 c\n")

    def test_new_asks_first(self):
        self.assertEqual(self.listing("10 a\nnew\nn"), "10 a\n")
        self.assertEqual(self.listing("10 a\nnew\ny"), "")

    def test_line_number_limits(self):
        output = self.edit("0 a\n65536 b\n99999999999 c\n65535 d\nlist\n")
        self.assertEqual(output.count("Line numbers are 1 to 65535"), 3)
        self.assertTrue(output.endswith("> list\n65535 d\n"))

    def test_unknown_commands_show_the_commands(self):
        for command in ("help", "lists", "run 5", "list x", "edit"):
            with self.subTest(command):
                self.assertIn("run  list", self.edit(command + "\n"))

    def test_long_line_stops_at_95_characters(self):
        output = self.listing("10 " + "x" * 120 + "\n")
        self.assertEqual(output, "10 " + "x" * 92 + "\n")

    def test_all_c_characters_can_be_typed(self):
        text = "abcxyzABCXYZ0123456789 !\"#$%&'()*+,-./:;<=>?@[\\]^_{|}~"
        self.assertEqual(self.listing(f"10 {text}\n"), f"10 {text}\n")

    def test_full_source_memory_refuses_the_line_and_keeps_the_program(self):
        text = "x" * 90
        lines = "".join(f"{number} {text}\n" for number in range(100, 280))
        output = self.edit(lines + "list 100-101\nlist 270-\n150 short\nlist 150\n")
        self.assertIn("Source memory is full", output)
        self.assertIn(f"> list 100-101\n100 {text}\n101 {text}\n", output)
        self.assertTrue(output.endswith("> list 150\n150 short\n"), output[-300:])

    def test_source_is_kept_after_a_program_ends(self):
        output = self.type("10 int main() { putnum(7); }\nrun\nlist\n" + CTRL_C, halts=2)
        self.assertIn("> run\n7\nHALTED\n\nSTARTING VM\n\nMPC C\n> list\n10 int main() { putnum(7); }\n", output)

    def test_damaged_source_memory_starts_empty(self):
        # A first program leaves random-looking bytes there, as at power-on.
        def poke(address, value):
            return (bytes([3, 0]) + value.to_bytes(4, "big") + bytes([3, 1])
                    + address.to_bytes(4, "big") + bytes([2, 0, 1]))
        magic = SYMBOLS["MAGIC"]
        for name, words in {
            "no marker": [(magic, 0x12345678)],
            "line without an end": [(magic, SYMBOLS["MAGIC_WORD"]), (magic + 4, 0x000A0541)],
            "long line": [(magic, SYMBOLS["MAGIC_WORD"]), (magic + 4, 0x000AFF41)],
        }.items():
            with self.subTest(name):
                # Run the pokes once, then restart into the prompt.
                pokes = b"".join(poke(address, value) for address, value in words)
                image = IMAGE
                jump = bytes([3, 12]) + len(image).to_bytes(4, "big") + bytes([3, 19, 0, 0, 0, 1, 6, 19, 12])
                patched = jump + image[len(jump):]
                restore = b"".join(
                    poke(offset, int.from_bytes(image[offset:offset + 4], "big"))
                    for offset in range(0, len(jump), 4))
                back = bytes([3, 12, 0, 0, 0, 0, 6, 19, 12])
                self.assertEqual(self.listing("", image=patched + pokes + restore + back), "")


class LanguageTests(Machine):
    def test_hello(self):
        self.assertEqual(self.run_c('int main() { puts("Hello, world!"); }'), "Hello, world!\n")

    def test_numbers_and_characters(self):
        self.assertEqual(self.body(r"""
            putnum(0); putchar(' '); putnum(-2147483648); putchar(' ');
            putnum(0x7fFF); putchar(' '); putnum(010); putchar(' ');
            putnum('A'); putchar('\\'); putchar('\''); putchar('"'); putnum('\0'); putnum('\n');"""),
            "0 -2147483648 32767 8 65\\'\"010")

    def test_strings(self):
        self.assertEqual(self.body(r"""
            char *s = "a\tb\"c" "joined"
              " twice";
            puts(s); putnum("xyz"[1]); putnum(""[0]);"""), 'a\tb"cjoined twice\n1210')

    def test_char_is_unsigned_and_truncates(self):
        self.assertEqual(self.run_c("""
            char g;
            char low(int n) { return n; }
            int take(char c) { return c; }
            int main() {
              char c = 300; int n;
              putnum(c); putchar(' ');
              n = c = 511; putnum(n); putchar(' ');
              c++; putnum(c); putchar(' ');
              n = --c; putnum(n); putchar(' ');
              g = -1; putnum(g); putchar(' ');
              putnum(low(257)); putchar(' '); putnum(take(513));
            }"""), "44 255 0 255 255 1 1")

    def test_char_stores_leave_neighbours_alone(self):
        self.assertEqual(self.run_c("""
            char a[4] = {1, 2, 3, 4};
            int after = 0x01020304;
            int main() {
              char x = 5; char y = 6; char z = 7; char b[3]; int n = 99;
              b[0] = 8; b[2] = 9; b[1] = 10; y = 255;
              a[3] = 200; a[1] = 100;
              putnum(x); putchar(' '); putnum(y); putchar(' '); putnum(z); putchar(' '); putnum(n);
              putchar(' '); putnum(b[0]); putnum(b[1]); putnum(b[2]); putchar(' ');
              putnum(a[0]); putnum(a[1]); putnum(a[2]); putnum(a[3]); putchar(' '); putnum(after);
            }"""), "5 255 7 99 8109 11003200 16909060")

    def test_globals(self):
        self.assertEqual(self.run_c("""
            int a, b = -5, *p;
            char c = 'x', s[] = "text", t[8] = "ab";
            int list[] = {1, 2, -3,}, zero[300], five[5] = {9};
            char *name = "named"; int last = 77;
            int main() {
              int i; int sum = 0;
              for (i = 0; i < 300; i++) sum += zero[i];
              putnum(a); putnum(b); putchar(c); puts(s); puts(t);
              putnum(t[7]); putnum(list[0] + list[1] + list[2]); putnum(sum);
              putnum(five[0]); putnum(five[4]); puts(name); putnum(last); putnum(p == 0);
            }"""), "0-5xtext\nab\n00090named\n771")

    def test_define_and_comments(self):
        self.assertEqual(self.run_c("""
            #define SIZE 4 // four
            #define LOW -SIZE
            #define LETTER 'q'
            /* a comment
               over "lines" */
            int a[SIZE];
            int main() { /* in * here **/ putnum(SIZE); putnum(LOW); putchar(LETTER); // end
              a[SIZE - 1] = 3; putnum(a[3]); }"""), "4-4q3")

    def test_pointers(self):
        self.assertEqual(self.run_c("""
            int n[5] = {10, 20, 30, 40, 50};
            char s[] = "hello";
            int swap(int *a, int *b) { int t = *a; *a = *b; *b = t; }
            int length(char *s) { char *p = s; while (*p) p++; return p - s; }
            int main() {
              int *p = n; int *q; int **pp = &p; int x = 1; int y = 2; char *t = s; char *u[2];
              putnum(*p++); putnum(*p); putnum(*++p); putnum(p[1]); putnum(p[-1]); putchar(' ');
              q = &n[4]; putnum(q - p); putnum(q > p); putnum(*(n + 3)); putnum(*(1 + n)); putchar(' ');
              p += 2; putnum(*p); p -= 4; putnum(*p); putchar(' ');
              **pp = 7; putnum(n[0]); *pp = q; putnum(*p); putnum((*p)++); putnum(n[4]); putchar(' ');
              swap(&x, &y); putnum(x); putnum(y); putnum(length(s)); putchar(*(t + 1)); putchar(' ');
              u[0] = s; u[1] = s + 2; puts(u[1]); putchar(*u[0]); putnum(&n[3] - n); putnum(p ? 1 : 0);
            }"""), "1020304020 214020 5010 7505051 215e llo\nh31")

    def test_assignment_forms(self):
        self.assertEqual(self.body("""
            int a = 5; int b; int c;
            a += 3; putnum(a); a -= 10; putnum(a); a *= -7; putnum(a); a /= 4; putnum(a);
            putchar(' ');
            a = 77; a %= 10; putnum(a); a <<= 3; putnum(a); a >>= 2; putnum(a);
            a &= 12; putnum(a); a |= 3; putnum(a); a ^= 9; putnum(a); putchar(' ');
            a = b = c = 4; putnum(a + b + c); putchar(' ');
            a = (b += 2) * (c -= 1); putnum(a); putnum(b); putnum(c); putchar(' ');
            a = b++ + ++c; putnum(a); putnum(b); putnum(c); putchar(' ');
            a = b-- - --c; putnum(a); putnum(b); putnum(c);"""),
            "8-2143 7561412156 12 1863 1074 463")

    def test_assignment_inside_conditions_and_unused_results(self):
        self.assertEqual(self.body("""
            int i; int n = 3; char c;
            if ((i = n) == 3) putnum(i);
            while (n--) putnum(n);
            c = 5; 1 ? c = 6 : 0; putnum(c);
            n ? i = 1 : (i = 2); putnum(i);
            i = 0; i++ || i++; putnum(i); i && (i = 9); putnum(i);"""), "32106129")

    def test_logic_is_short_circuit_and_gives_0_or_1(self):
        self.assertEqual(self.run_c("""
            int calls;
            int say(int n) { calls++; return n; }
            int main() {
              putnum(say(0) && say(1)); putnum(calls); putnum(say(5) || say(1)); putnum(calls);
              putnum(say(2) && say(4)); putnum(calls); putnum(0 || 0); putnum(!5); putnum(!0);
              putnum(1 || 0 && 0); putnum(3 && !0 || 0);
            }"""), "01121400111")

    def test_if_else_chains(self):
        self.assertEqual(self.run_c("""
            int grade(int n) {
              if (n > 8) return 'A'; else if (n > 5) { return 'B'; } else if (n) ; else return 'D';
              return 'C';
            }
            int main() { putchar(grade(9)); putchar(grade(6)); putchar(grade(1)); putchar(grade(0));
              if (0) if (1) putchar('x'); else putchar('y'); putchar('.'); }"""), "ABCD.")

    def test_loops(self):
        self.assertEqual(self.body("""
            int i; int j; int n = 0;
            for (i = 0; i < 10; i++) { if (i == 3) continue; if (i == 6) break; putnum(i); }
            putchar(' ');
            while (1) { n++; if (n < 5) continue; break; }
            putnum(n); putchar(' ');
            for (i = 0; i < 3; i++) for (j = 0; j < 3; j++) { if (j > i) break; putnum(i * 10 + j); }
            putchar(' ');
            for (;;) { if (n-- == 0) break; }
            putnum(n); putchar(' ');
            for (int k = 3, m = (1 + 2) * 3; k; k--) putnum(k + m);"""),
            "01245 5 01011202122 -1 121110")

    def test_for_restores_the_name_after_the_loop(self):
        self.assertEqual(self.body("""
            int i = 42;
            for (int i = 0; i < 2; i++)
              putnum(i);
            i++;
            putnum(i);
            for (int k = 0; k < 2; k++) ;
            { int i = 7; putnum(i); } i++; putnum(i);"""), "0143744")

    def test_recursion_and_prototypes(self):
        self.assertEqual(self.run_c("""
            int odd(int n); int unused(char *, int[], int);
            int even(int n) { return n == 0 ? 1 : odd(n - 1); }
            int odd(int n) { return n == 0 ? 0 : even(n - 1); }
            int fib(int n) { if (n < 2) return n; return fib(n - 1) + fib(n - 2); }
            void hanoi(int n, char a, char b, char c) {
              if (n == 0) return;
              hanoi(n - 1, a, c, b); putchar(a); putchar(c); putchar(' '); hanoi(n - 1, b, a, c);
            }
            int main(void) { putnum(even(10)); putnum(odd(7)); putnum(even(7)); putnum(fib(15));
              putchar(' '); hanoi(3, 'A', 'B', 'C'); }"""), "110610 AC AB CB AC BA BC AC ")

    def test_calls_inside_expressions_keep_live_values(self):
        self.assertEqual(self.run_c("""
            int f(int a, int b, int c) { int big = a * 100; return big + b * 10 + c; }
            int g(int n) { return n + 1; }
            int main() {
              int a = 3; int v[4];
              putnum(a + g(4) * g(5)); putchar(' ');
              putnum(1 + (2 + (3 + f(1, g(1), g(g(1)))))); putchar(' ');
              v[g(0)] = g(8) - g(1); putnum(v[1]); putchar(' ');
              v[g(1)] = 1; v[g(1)] += f(0, 0, g(5)) << g(0); putnum(v[2]);
            }"""), "33 129 7 13")

    def test_deep_expressions(self):
        self.assertEqual(self.run_c("""
            int v[3]; char c;
            int f(int a, int b) { return a - b; }
            int main() {
              putnum(1+(2+(3+(4+(5+(6+(7+(8+(9+(10+(11+(12+f(90, 1+(2+(3+(4+(5+6)))))))))))))))));
              putchar(' ');
              putnum(1 | 2 ^ 4 & 8 == 9 < 10 << 11 + 12 * f(2, 1)); putchar(' ');
              1+(1+(1+(1+(1+(1+(v[1+(1+(1-1))] = c = 300))))));
              putnum(v[2]); putnum(1+(1+(1+(1+(1+(1+(1+(v[2] += 3)--))))))-7);
            }""".replace("(v[2] += 3)--", "(v[2] += 3)")), "147 3 4447")

    def test_names_hide_outer_names_and_built_ins(self):
        self.assertEqual(self.run_c("""
            int x = 1;
            int puts(int n) { putnum(n + 1000); }
            int f(int x) { { int x = 3; putnum(x); } return x; }
            int main() { int y = x; { int x = 5; putnum(x); } putnum(x); putnum(y); putnum(f(2)); puts(1); }"""),
            "511321001")

    def test_large_frame_and_array(self):
        self.assertEqual(self.body("""
            char sieve[2000]; int i; int j; int count = 0;
            for (i = 0; i < 2000; i++) sieve[i] = 1;
            for (i = 2; i < 2000; i++)
              if (sieve[i]) { count++; for (j = i + i; j < 2000; j += i) sieve[j] = 0; }
            putnum(count);"""), "303")

    def test_exit_and_return_from_main(self):
        self.assertEqual(self.run_c("void f() { putchar('a'); exit(); } int main() { f(); putchar('b'); }"), "a")
        self.assertEqual(self.run_c("int main() { putchar('a'); return 0; putchar('b'); }"), "a")

    def test_division_matches_the_machine(self):
        self.assertEqual(self.body("""
            putnum(-7 / 2); putnum(-7 % 2); putnum(7 / -2); putnum(5 / 0); putnum(5 % 0); putnum(-16 >> 2);"""),
            "-3-1-3-15-4")

    def random_expression(self, depth):
        if depth == 0 or random.random() < 0.12:
            return random.choice(["a", "b", "c", "d", "k", "v[i]", "v[a & 3]", "*p", "f(b, 3)",
                                  str(random.randrange(10)), str(random.randrange(100000)), "0x7fffffff"])
        left, right = self.random_expression(depth - 1), self.random_expression(depth - 1)
        kind = random.randrange(12)
        if kind == 0:
            return f"({left} {random.choice('/%')} ((({right}) & 15) + 1))"
        if kind == 1:
            return f"({left} {random.choice(['<<', '>>'])} (({right}) & 31))"
        if kind == 2:
            return f"({random.choice('-~!')}({left}))"
        if kind == 3:
            return f"({left} ? {right} : {self.random_expression(depth - 1)})"
        if kind == 4:
            return f"f({left}, {right})"
        if kind == 5:
            return f"(d {random.choice(['=', '+=', '-=', '^=', '|='])} {left})"
        operator = random.choice("+ - * & | ^ < > <= >= == != && ||".split())
        # Without its own parentheses this also checks precedence.
        return f"{left} {operator} {right}" if random.random() < 0.5 else f"({left} {operator} {right})"

    def test_random_expressions_match_gcc(self):
        random.seed(328)
        for round_number in range(12):
            statements = []
            for _ in range(14):
                expression = self.random_expression(3)
                while len(expression) > 78 or expression.count("d ") > 1 or (
                        "(d " in expression and expression.count("d") > 1):
                    expression = self.random_expression(3)
                statements.append(f"x = {expression};\nputnum(x); putchar(' '); putnum(d); putchar(',');")
            source = "\n".join([
                "int v[4] = {3, -9, 1000000, 7};",
                "int f(int x, int y) { return x * 3 - y; }",
                "int main() {",
                f"int a = {random.randrange(-99, 99)}; int b = {random.randrange(-10**9, 10**9)};",
                f"int c = {random.randrange(9)}; int d = {random.randrange(-999, 999)}; char k = 200;",
                "int i = 2; int *p = v + 1; int x;", *statements, "}"])
            with self.subTest(round=round_number):
                self.assertEqual(self.run_c(source), self.gcc(source), source)

    def gcc(self, source):
        path = self.directory / "reference.c"
        path.write_text(GCC_PRELUDE + source)
        exe = self.directory / "reference.exe"
        subprocess.run([GCC, "-std=gnu11", "-w", "-O1", "-fwrapv", "-funsigned-char", str(path), "-o", str(exe)],
                       check=True, capture_output=True)
        return subprocess.run([str(exe)], capture_output=True, check=False).stdout.decode("ascii")

    def test_whole_programs_match_gcc(self):
        programs = {
            "sort": """
                int n[12] = {5, -3, 99, 0, 42, 17, -80, 6, 6, 1000, 2, -1};
                void sort(int *a, int low, int high) {
                  int i = low; int j = high; int pivot = a[(low + high) / 2]; int t;
                  while (i <= j) {
                    while (a[i] < pivot) i++;
                    while (a[j] > pivot) j--;
                    if (i <= j) { t = a[i]; a[i++] = a[j]; a[j--] = t; }
                  }
                  if (low < j) sort(a, low, j);
                  if (i < high) sort(a, i, high);
                }
                int main() { int i; sort(n, 0, 11); for (i = 0; i < 12; i++) { putnum(n[i]); putchar(' '); } }""",
            "queens": """
                #define N 6
                int column[N]; int solutions;
                int safe(int row, int c) {
                  int r; int d;
                  for (r = 0; r < row; r++) {
                    d = column[r] - c; if (d < 0) d = -d;
                    if (d == 0 || d == row - r) return 0;
                  }
                  return 1;
                }
                void place(int row) {
                  int c;
                  if (row == N) { solutions++; return; }
                  for (c = 0; c < N; c++) if (safe(row, c)) { column[row] = c; place(row + 1); }
                }
                int main() { place(0); putnum(solutions); }""",
            "text": """
                char buffer[40];
                char *reverse(char *s) {
                  char *end = s; char *start = s; char t;
                  while (*end) end++;
                  while (start < --end) { t = *start; *start++ = *end; *end = t; }
                  return s;
                }
                char *copy(char *to, char *from) { char *p = to; while (*p++ = *from++) ; return to; }
                int hash(char *s) { int h = 5381; while (*s) h = h * 33 ^ *s++; return h; }
                int main() { copy(buffer, "A man, a plan"); puts(reverse(buffer)); putnum(hash(buffer));
                  putnum(buffer[0] == 'n' && buffer[12] == 'A'); }""",
        }
        for name, source in programs.items():
            with self.subTest(name):
                self.assertEqual(self.run_c(source), self.gcc(source).replace("\r", ""))


class InputTests(Machine):
    def test_getchar_and_gets(self):
        output = self.run_c("""
            char line[6];
            int main() {
              int n = gets(line, 6);
              putnum(n); puts(line); putnum(getchar()); putchar(getchar()); putnum(getchar());
            }""", "abcdefg\bZ\nQ{\n")
        self.assertEqual(output, "abcde\a\a\b \bZ\n5abcdZ\n81{10")

    def test_gets_with_no_room(self):
        self.assertEqual(self.run_c("""
            char g[4] = {1, 2, 3, 4};
            int main() { putnum(gets(g, 0)); putnum(g[0]); putnum(gets(g, 1)); putnum(g[0]); putnum(g[1]); }""",
                                    "\n"), "01\n002")

    def test_ctrl_c_stops_loops_and_waiting(self):
        for statement in ("while (1) ;", "for (;;) putchar('.');", "getchar();"):
            with self.subTest(statement):
                keys = self.directory / "source.txt"
                keys.write_bytes((self.numbered(f"int main() {{ {statement} }}") + "run\n").encode())
                output = self.vm("--type-file", str(keys), "--key-events", "3000000:+14,3001000:+21",
                                 "--halts", "1", limit=20_000_000)
                self.assertTrue(output.endswith(HALTED), output[-200:])
                self.assertEqual(self.state["status"], "halted")

    def test_keys_held_when_a_program_stops_are_not_typed(self):
        keys = self.directory / "source.txt"
        keys.write_bytes((self.numbered("int main() { while (1) ; }") + "run\n").encode())
        # Ctrl+C, then let go of Ctrl long before C.
        output = self.until_limit(3_500_000, "--type-file", str(keys), "--key-events",
                                  "3000000:+14,3001000:+21,3100000:-14,3250000:-21")
        self.assertTrue(output.endswith(HALTED + START + b"> "), output[-120:])

    def test_held_key_repeats(self):
        output = self.until_limit(150_000_000, "--key-events", "100000:+1C")
        self.assertRegex(output, rb"> a+$")

    def test_keydown_serial_and_millis(self):
        self.assertEqual(self.body("""
            int t = millis();
            putnum(keydown(0x1C)); putnum(serial_read()); serial_write(10); putnum(millis() - t < 1000);
            putnum(t >= 2000);"""), "0-1\n11")


class ErrorTests(Machine):
    CASES = {
        "missing semicolon": ("int main() {\nputchar('A')\n}", "line 20: ';' expected"),
        "missing bracket": ("int main() {\nputnum((1 + 2);\n}", "line 20: ')' expected"),
        "missing brace": ("int main() {\nputnum(1);\n", "line 20: '}' expected"),
        "open comment": ("int main() { }\n/* never\nclosed", "line 30: comment is not closed"),
        "open string": ('int main() {\nputs("abc);\n}', "line 20: text is not closed"),
        "open character": ("int main() {\nputchar('a);\n}", "line 20: bad character constant"),
        "empty character": ("int main() {\nputchar('');\n}", "line 20: bad character constant"),
        "bad escape": ("int main() {\nputchar('\\q');\n}", "line 20: unknown \\ escape"),
        "bad number": ("int main() {\nputnum(12ab);\n}", "line 20: bad number"),
        "bad octal": ("int main() {\nputnum(09);\n}", "line 20: bad number"),
        "bad hexadecimal": ("int main() {\nputnum(0x);\n}", "line 20: bad number"),
        "bad character": ("int main() {\n@\n}", "line 20: character not allowed here"),
        "unknown name": ("int main() {\nfoo = 1;\n}", "line 20: unknown name foo"),
        "duplicate local": ("int main() {\nint a; int a;\n}", "line 20: a is already defined"),
        "duplicate parameter": ("int f(int a,\nint a) { }", "line 20: a is already defined"),
        "parameter again": ("int f(int a) {\nint a; }", "line 20: a is already defined"),
        "duplicate global": ("int a;\nint a;", "line 20: a is already defined"),
        "duplicate function": ("int f() { }\nint f() { }", "line 20: f is already defined"),
        "prototype mismatch": ("int f(int a);\nint f() { }", "line 20: parameters do not match"),
        "argument count": ("int main() {\nputnum(1, 2);\n}", "line 20: wrong number of arguments for putnum"),
        "not assignable": ("int main() {\n5 = 1;\n}", "line 20: this cannot be changed"),
        "array assigned": ("int a[3]; int b[3];\nint main() {\na = b;\n}", "line 30: this cannot be changed"),
        "not a pointer": ("int main() { int a;\n*a = 1;\n}", "line 20: this is not a pointer or an array"),
        "no address": ("int main() { int *p;\np = &5;\n}", "line 20: this has no address"),
        "pointer sum": ("int main() { int *p;\np = p + p;\n}", "line 20: pointers cannot be used like this"),
        "void value": ("void f() { }\nint main() {\nputnum(f());\n}", "line 30: a void function has no value"),
        "void variable": ("int main() {\nvoid a;\n}", "line 20: variables cannot be void"),
        "void pointer": ("int main() {\nvoid *a;\n}", "line 20: void pointers are not supported"),
        "cast": ("int main() {\nputnum((int) 5);\n}", "line 20: casts are not supported"),
        "struct": ("struct a { int b; };", "line 10: struct is not supported"),
        "do": ("int main() {\ndo { } while (1);\n}", "line 20: do is not supported"),
        "include": ("#include <stdio.h>", "line 10: only #define is supported"),
        "break outside": ("int main() {\nbreak;\n}", "line 20: this must be inside a loop"),
        "stray else": ("int main() {\nelse ;\n}", "line 20: expression expected"),
        "no expression": ("int main() {\nputnum();\n}", "line 20: wrong number of arguments for putnum"),
        "dangling operator": ("int main() {\nputnum(1 +);\n}", "line 20: expression expected"),
        "type missing": ("foo;", "line 10: type expected"),
        "name missing": ("int 5;", "line 10: name expected"),
        "array size": ("int a[0];", "line 10: bad array size"),
        "unsized array": ("int a[];", "line 10: array size expected"),
        "too many values": ("int a[2] = {1, 2, 3};", "line 10: too many values"),
        "local array values": ("int main() {\nint a[2] = {1};\n}", "line 20: only global arrays can have initial values"),
        "constant": ("int a = 1;\nint b = a;", "line 20: constant expected"),
        "undefined function": ("int f();\nint main() { f(); }", "function not defined: f"),
        "no main": ("int f() { }", "int main() is missing"),
        "empty": ("", "int main() is missing"),
        "too much memory": ("int a[8000];\nint main() { }", "line 10: out of memory"),
        "too much memory twice": ("char a[20000];\nchar b[20000];\nint main() { }", "line 20: out of memory"),
    }

    def test_each_error_names_its_line(self):
        for name, (source, expected) in self.CASES.items():
            with self.subTest(name):
                self.assertEqual(self.error(source), expected)

    def test_deep_nesting_is_an_error_not_a_crash(self):
        for piece in "(-!{":
            with self.subTest(piece):
                lines = "\n".join([" ".join(piece * 40)] * 6)
                start = "" if piece == "{" else "putnum("
                self.assertIn("nested too deeply", self.error(f"int main() {{\n{start}\n{lines}\n"))

    def test_code_filling_memory_is_an_error(self):
        line = "a=a*a+a*a-a*a+a*a-a*a+a*a-a*a+a*a-a*a+a*a-a*a+a*a-a*a+a*a-a*a+a*a-a*a+a*a-a;"
        source = "int a;\nint main() {\n" + "\n".join([line] * 130) + "\n}"
        self.assertIn("out of memory", self.error(source))

    def test_program_can_be_fixed_and_run_after_an_error(self):
        output = self.type("10 int main() {\n20 putchar('A')\n30 }\nrun\n20 putchar('B');\nrun\n")
        self.assertIn("line 20: ';' expected\n", output)
        self.assertTrue(output.endswith("> run\nB\nHALTED\n"), output)


if __name__ == "__main__":
    if "--exe" in sys.argv:
        position = sys.argv.index("--exe")
        EXE = Path(sys.argv[position + 1]).resolve()
        del sys.argv[position:position + 2]
    unittest.main(verbosity=2)
