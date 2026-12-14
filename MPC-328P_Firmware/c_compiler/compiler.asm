; One-pass C compiler: reads the stored source, writes bytecode at CODE.
;
; An expression at depth n leaves its value in register n, so "d0" in a gen
; line is register DEP. While LV is nonzero, d0 holds the address of a value of
; type TYP instead, and rvalue loads it.
;
; Types: 0 void, 1 char, 2 int, plus 4 for each level of pointer.
; Forward jumps are chained through their own address fields until patched.

.reg TYP r5                     ; type of the current expression
.reg DEP r6                     ; expression depth
.reg OUT r7                     ; next output byte
.reg POS r8                     ; next source character
.reg TOK r9                     ; current token
.reg VAL r15                    ; its value (number), or text (string)
.reg SYM r16                    ; its symbol record, or 0
.reg LV r17
.reg LIM FP                     ; OUT must stay below this

; While a compiled program runs these three hold:
.reg CTRL r15                   ; PS/2 code of left Ctrl
.reg CKEY r16                   ; PS/2 code of C
.reg STOP r17                   ; address of HALT

.equ CODE 0x8000
.equ SYMBOLS_TOP 0xF800         ; symbol records grow down from here
.equ STACK_LIMIT 0xF900         ; and the compiler's stack stops here
.equ DEPTH_MAX 5                ; deeper expressions start again at r0

; Symbol record: name hash, kind << 8 | parameters, name address << 8 | length,
; type, value
.equ S_KIND 4
.equ S_NAME 8
.equ S_TYPE 12
.equ S_VALUE 16
.equ S_SIZE 20
.equ GLOBAL 1
.equ GLOBAL_ARRAY 2
.equ LOCAL 3
.equ LOCAL_ARRAY 4
.equ FUNCTION 5
.equ PROTOTYPE 6                ; S_VALUE chains the calls to patch
.equ DEFINE 7
.equ KEYWORD 8

; Tokens: 0 end of source, the character codes of an operator (">>=" is
; 0x3E3E3D), or one of these
.equ T_NUMBER 1
.equ T_STRING 2
.equ T_NAME 3
.equ T_VOID 0x80                ; 0x80 + type
.equ T_INT 0x82
.equ T_IF 0x83
.equ T_ELSE 0x84
.equ T_WHILE 0x85
.equ T_FOR 0x86
.equ T_BREAK 0x87
.equ T_CONTINUE 0x88
.equ T_RETURN 0x89
.equ T_UNSUPPORTED 0x8A

.var SYMP                       ; newest symbol
.var SCOPE                      ; symbols below this belong to the current block
.var LINE                       ; line of the current token
.var PLINE                      ; line of the token before it
.var NHASH                      ; the last name read
.var NNAME
.var BASE                       ; type before the * in a declaration
.var FRAME                      ; bytes of locals in use
.var FRAME_MAX
.var BREAKS                     ; chains of jumps to patch
.var CONTINUES
.var LOOPS                      ; loop nesting
.var RESULT                     ; an assignment's result code starts here
.var RESULT_END                 ; and ends here: dropped if nothing uses it
.var FTYPE                      ; return type of the function being compiled
.var FSYM
.var FNEW
.var PARAMS

compile:
        li SP,STACK_TOP
        li OUT,CODE
        li r0,SYMBOLS_TOP
        stv r0,SYMP
        stv r0,SCOPE
        li LIM,SYMBOLS_TOP-64
        mov DEP,ZERO
        mov LV,ZERO
        stv ZERO,LINE
        stv ZERO,LOOPS
        stv ZERO,RESULT_END
        li POS,SOURCE-1         ; the 0 that ends MAGIC
        call next
        jmp top_level

; --- Errors ----------------------------------------------------------------

; The message follows the call. A \1 in it prints the last name read.
error:
        ldv r0,LINE
        call print_line
        pop r1
er1:    ldb r0,r1
        inc r1
        jz r0,er4
        beq r0,1,er2
        call putch
        jmp er1
er2:    call print_name
        jmp er1
er4:    call newline
        jmp prompt

print_line:
        push r0
        print "line "
        pop r0
        call putdec
        print ": "
        ret

; Print the name described by NNAME. Keeps r1.
print_name:
        ldv r2,NNAME
        and r3,r2,255
        shr r2,r2,8
pn1:    jz r3,pn2
        ldb r0,r2
        serout r0
        inc r2
        dec r3
        jmp pn1
pn2:    ret

; Require token r0 and move past it. A missing one is reported on the line
; where it belongs: that of the token before.
expect_inline:                  ; the same, with the character after the call
        pop r1
        ldb r0,r1
        inc r1
        push r1
expect:
        bne TOK,r0,ex1
        jmp next
ex1:    push r0
        ldv r0,PLINE
        call print_line
        li r1,39
        serout r1
        pop r0
        serout r0
        serout r1
        print " expected\n"
        jmp prompt

out_of_memory:
        error "out of memory"

; --- Reading tokens --------------------------------------------------------

; Read the next token into TOK, VAL, SYM. Uses r0 to r4.
next:
        ldv r0,LINE
        stv r0,PLINE
next_char:
        ldb r0,POS
        jz r0,next_line
        bltu 32,r0,nx1
        inc POS
        jmp next_char
next_line:
        add r1,POS,1
        ld r1,r1
        shr r1,r1,16
        mov TOK,ZERO
        jz r1,nx_ret
        stv r1,LINE
        add POS,POS,4
        jmp next_char

nx1:    li r1,CLASSES
        add r1,r1,r0
        ldb r1,r1
        jz r1,nx_bad
        bltu r1,0x80,nx_word
        beq r0,39,nx_character
        beq r0,'"',nx_string

        ld r2,POS               ; punctuation: look at three characters
        shr r3,r2,8
        and r3,r3,255
        shr r2,r2,16
        and r2,r2,255
        inc POS
        mov TOK,r0
        bne r0,'/',nx2
        beq r2,'/',nx_line_comment
        beq r2,'*',nx_comment
nx2:    bne r2,r0,nx3
        and r4,r1,1
        jz r4,nx3
        call nx_join            ; doubled, such as && or <<
        beq r0,'<',nx4
        bne r0,'>',nx_ret
nx4:    mov r2,r3
        jmp nx5
nx3:    and r4,r1,2
        jz r4,nx_ret
nx5:    bne r2,'=',nx_ret
nx_join:
        shl r4,TOK,8
        or TOK,r4,r2
        inc POS
nx_ret: ret
nx_bad: error "character not allowed here"

nx_line_comment:
        ldb r0,POS
        jz r0,next_line
        inc POS
        jmp nx_line_comment

nx_comment:
        inc POS
nx_c1:  ld r0,POS
        shr r1,r0,C24
        jz r1,nx_c2
        inc POS
        shr r0,r0,16
        bne r0,0x2A2F,nx_c1     ; "*/"
        inc POS
        jmp next_char
nx_c2:  add r1,POS,1
        ld r1,r1
        shr r1,r1,16
        jz r1,nx_c3
        stv r1,LINE
        add POS,POS,4
        jmp nx_c1
nx_c3:  error "comment is not closed"

nx_character:
        inc POS
        ldb r0,POS
        beq r0,39,nx_bad_character
        call read_character
        mov VAL,r0
        ldb r0,POS
        bne r0,39,nx_bad_character
        inc POS
        mov TOK,ONE
        ret
nx_bad_character:
        error "bad character constant"

nx_string:
        inc POS
        mov VAL,POS
nx_s1:  ldb r0,POS
        beq r0,'"',nx_s2
        call read_character
        jmp nx_s1
nx_s2:  inc POS
        mov TOK,TWO
        ret

; Read one character of a string or character constant -> r0. Uses r1 to r3.
read_character:
        ldb r0,POS
        jz r0,rc_open
        inc POS
        bne r0,92,nx_ret
        ldb r1,POS
        inc POS
        li r2,ESCAPES
rc1:    ld r3,r2
        shr r0,r3,C24
        jz r0,rc_bad
        add r2,r2,2
        bne r0,r1,rc1
        shr r0,r3,16
        and r0,r0,255
        ret
rc_open:
        error "text is not closed"
rc_bad: error "unknown \\ escape"

ESCAPES:
        .byte 'n',10,'r',13,'t',9,'b',8,'0',0,92,92,39,39,34,34,0,0

nx_word:
        bltu '9',r0,nx_name

        li r1,10                ; number: r1 base, VAL value
        mov VAL,ZERO
        bne r0,'0',nx_n1
        li r1,8
        add r2,POS,1
        ldb r2,r2
        or r2,r2,32
        bne r2,'x',nx_n1
        li r1,16
        add POS,POS,2
        call digit
        bgeu r0,r1,nx_bad_number
nx_n1:  call digit
        bltu 126,r0,nx_n2       ; punctuation, a space or the end
        bgeu r0,r1,nx_bad_number
        mul VAL,VAL,r1
        add VAL,VAL,r0
        inc POS
        jmp nx_n1
nx_n2:  mov TOK,ONE
        ret
nx_bad_number:
        error "bad number"

; Class of the character at POS, less 1 -> r0: its value if it is a digit
digit:
        ldb r0,POS
        li r2,CLASSES
        add r0,r0,r2
        ldb r0,r0
        dec r0
        ret

nx_name:
        mov r1,POS              ; r1 start, r2 hash
        mov r2,ZERO
        li r3,0x9E3779B1
        li r4,CLASSES
nx_i1:  ldb r0,POS
        add A,r0,r4
        ldb A,A
        dec A
        bltu 126,A,nx_i2
        add r2,r2,r0
        mul r2,r2,r3
        inc POS
        jmp nx_i1
nx_i2:  stv r2,NHASH
        sub r0,POS,r1
        shl r1,r1,8
        or r1,r1,r0
        stv r1,NNAME
        li TOK,T_NAME
        call lookup
        jz SYM,nx_ret
        add r0,SYM,S_KIND
        ld r0,r0
        shr r0,r0,8
        bltu r0,DEFINE,nx_ret
        add r1,SYM,S_VALUE
        ld VAL,r1
        mov TOK,ONE
        beq r0,DEFINE,nx_ret
        mov TOK,VAL
        bne TOK,T_UNSUPPORTED,nx_ret
        error "\1 is not supported"

; Find the name in NHASH, NNAME -> SYM, or 0. Uses r0 to r4.
lookup:
        ldv r0,NHASH
        ldv r1,NNAME
        ldv SYM,SYMP            ; newest first, so inner blocks hide outer ones
        li r2,SYMBOLS_TOP
        call lk1
        jnz SYM,nx_ret
        li SYM,BUILTINS
        li r2,BUILTINS_END
lk1:    li r3,S_SIZE
        li r4,lk2
lk2:    bgeu SYM,r2,lk_none
        ld A,SYM
        beq A,r0,lk4
lk3:    add SYM,SYM,r3
        jr r4
lk_none:
        mov SYM,ZERO
        ret
lk4:    push r0,r1,r2           ; same hash: compare the text too
        add r0,SYM,S_NAME
        ld r0,r0
        xor r2,r0,r1
        and r2,r2,255
        jnz r2,lk6
        and r2,r1,255
        shr r0,r0,8
        shr r1,r1,8
lk5:    ldb A,r0
        ldb B,r1
        xor A,A,B
        jnz A,lk6
        inc r0
        inc r1
        dec r2
        jnz r2,lk5
        pop r2,r1,r0
        ret
lk6:    pop r2,r1,r0
        jmp lk3

; --- Writing code ----------------------------------------------------------

; Copy the instruction bytes after the call (a count, then bytes; 0xC0 + k is
; register DEP + k). Uses r0 to r3.
gen:
        pop r0
        bgeu OUT,LIM,out_of_memory
        ldb r1,r0
        li r3,0xC0
gn1:    inc r0
        ldb r2,r0
        bltu r2,r3,gn2
        sub r2,r2,r3
        add r2,r2,DEP
gn2:    shl r2,r2,C24
        st r2,OUT
        inc OUT
        dec r1
        jnz r1,gn1
        inc r0
        jr r0

; Write the word r0. Keeps r0 to r4.
word:
        bgeu OUT,LIM,out_of_memory
        st r0,OUT
        add OUT,OUT,4
        ret

; Write the byte r0
byte:
        bgeu OUT,LIM,out_of_memory
        shl B,r0,C24
        st B,OUT
        inc OUT
        ret

; Load the constant r0 into d0
load_constant:
        push r0
        gen LDI d0
        pop r0
        jmp word

; Forward jumps. r0 is the chain to add this one to, or 0 -> r0 the new chain.
jump:
        call jump_address
        gen JMPNZ ONE T
        mov r0,r4
        ret
jump_if_zero:
        call jump_address
        gen JMPLT d0 ONE T
        mov r0,r4
        ret
jump_if_not_zero:
        call jump_address
        gen JMPNZ d0 T
        mov r0,r4
        ret
jump_address:
        push r0
        gen LDI T
        pop r0
        mov r4,OUT
        jmp word

; Make every jump in chain r0 arrive here
patch:
        stv ZERO,RESULT_END     ; code before this point is now fixed
pt1:    jz r0,pt2
        ld r1,r0
        st OUT,r0
        mov r0,r1
        jmp pt1
pt2:    ret

; Jump back to r0, after checking for Ctrl+C. Keeps r4.
loop_back:
        push r0
        gen KBHDN A CTRL KBHDN B CKEY AND A B A JMPNZ A STOP LDI T
        pop r0
        call word
        gen JMPNZ ONE T
        ret

; Turn d0 from an address into the value there
rvalue:
        jz LV,rv2
        mov LV,ZERO
        beq TYP,1,rv1
        gen LD d0 d0
        ret
rv1:    mov TYP,TWO
        gen LD d0 d0 SHR d0 C24 d0
        ret
rv2:    jnz TYP,pt2
        error "a void function has no value"

; Store d1 at address d0, as type TYP
store:
        beq TYP,1,st1
        gen ST d1 d0
        ret
st1:    gen LD A d0 AND A MASK A SHL d1 C24 B OR A B A ST A d0
        ret

; The value of an assignment: d1, converted to TYP
assigned_value:
        stv OUT,RESULT
        beq TYP,1,av1
        gen MOV d0 d1
        jmp av2
av1:    gen SHL d1 C24 d0 SHR d0 C24 d0
av2:    stv OUT,RESULT_END
        mov LV,ZERO
        ret

; Copy the string at VAL, with its ending 0, joining any strings after it.
; Moves to the next token.
string_data:
        push POS
        mov POS,VAL
sd1:    ldb r0,POS
        beq r0,'"',sd2
        call read_character
        call byte
        jmp sd1
sd2:    mov r0,ZERO
        call byte
        pop POS
        call next
        bne TOK,T_STRING,pt2
        dec OUT
        jmp string_data

; --- Expressions -----------------------------------------------------------

; A value in d0
expression:
        mov r0,ONE
        call expr
        jmp rvalue

; An expression whose value is not used
expression_statement:
        mov r0,ONE
        call expr
        mov LV,ZERO
        ldv r0,RESULT_END
        bne r0,OUT,xs1
        ldv OUT,RESULT
xs1:    stv ZERO,RESULT_END
        ret

; Operators of precedence r0 and above
expr:
        bltu DEPTH_MAX,DEP,ep_deep
        push r0
        call unary
ep1:    li r4,OPERATORS
        li r3,OPERATORS_END
ep2:    ld r0,r4
        beq r0,TOK,ep3
        add r4,r4,12
        bltu r4,r3,ep2
        and r0,TOK,255          ; anything else ending in = is like +=
        bne r0,'=',ep_done
        ld r0,SP
        bltu 1,r0,ep_done
        call compound_assignment
        jmp ep1
ep3:    add r0,r4,4
        ld r1,r0                ; precedence, parameter, handler
        shr r2,r1,C24
        ld r0,SP
        bltu r2,r0,ep_done
        push r4                 ; for binary
        li r0,0xFFFF
        and r1,r1,r0
        callr r1
        pop r4
        mov LV,ZERO
        jmp ep1
ep_done:
        pop r0
        ret
ep_deep:                        ; free the registers, as for a function call
        push DEP
        push r0
        call save_registers
        pop r0
        call expr
        pop DEP
        jmp restore_registers

assignment:
        call need_lvalue
        push TYP
        call next
        inc DEP
        call expression
        dec DEP
        pop TYP
        call store
        jmp assigned_value

compound_assignment:
        call need_lvalue
        push TYP
        shr r0,TOK,8            ; "+=" -> "+"
        li r4,OPERATORS
ca1:    ld r1,r4
        beq r1,r0,ca2
        add r4,r4,12
        jmp ca1
ca2:    push r4
        call load_d1
        call next
        add DEP,DEP,2
        call expression
        dec DEP
        pop r4
        ld r1,SP
        call operate
        dec DEP
        pop TYP
        call store
        jmp assigned_value

; Copy the value at address d0 to d1, keeping the address
load_d1:
        beq TYP,1,ld1
        gen LD d1 d0
        ret
ld1:    gen LD d1 d0 SHR d1 C24 d1
        ret

need_lvalue:
        jnz LV,pt2
        error "this cannot be changed"

conditional:
        call rvalue
        call next
        mov r0,ZERO
        call jump_if_zero
        push r0
        call expression
        push TYP
        expect ':'
        mov r0,ZERO
        call jump
        pop r1
        pop r2
        push r1
        push r0
        mov r0,r2
        call patch
        mov r0,TWO
        call expr
        call rvalue
        pop r0
        call patch
        pop r1
        bgeu TYP,r1,cn1         ; p ? p : 0 is a pointer
        mov TYP,r1
cn1:    ret

logical_and:
        call rvalue
        mov r0,ZERO
        call jump_if_zero
        li r1,5
        jmp lg1
logical_or:
        call rvalue
        mov r0,ZERO
        call jump_if_not_zero
        li r1,4
lg1:    push r0
        push r1
        call next
        pop r0
        call expr
        call rvalue
        pop r0
        call patch
        li r2,0x07120000        ; JMPLT ZERO, d0, T
        shl r0,DEP,8
        or r2,r2,r0
        mov r3,ZERO
        jmp truth

; Called by expr, which leaves the operator's table entry on the stack
binary:
        call rvalue
        push TYP
        call next
        inc DEP
        add r0,SP,8             ; past TYP and the return address
        ld r4,r0
        add r4,r4,4
        ldb r0,r4
        inc r0                  ; left to right: the right side binds tighter
        call expr
        call rvalue
        dec DEP
        pop r1
        add r0,SP,4
        ld r4,r0

; Apply operator r4 to d0, of type r1, and d1, of type TYP -> d0, TYP
operate:
        add r0,r4,4
        ld r0,r0
        shr r0,r0,16
        and r0,r0,255           ; parameter
        add r2,r4,8
        ld r2,r2
        jr r2

; r0 opcode: "op d0, d1, d0"
op_simple:
        mov TYP,TWO
emit_op:
        shl r0,r0,C24
        li r2,0x010101
        mul r2,r2,DEP
        or r0,r0,r2
        add r0,r0,0x100
        jmp word

op_add:
        bltu r1,4,ad1
        bgeu TYP,4,ad_bad
        mov TYP,r1
        call scale_d1
        jmp ad2
ad1:    bltu TYP,4,ad2
        beq TYP,5,ad2
        gen SHL d0 TWO d0
ad2:    li r0,4
        jmp emit_op
ad_bad: error "pointers cannot be used like this"

op_subtract:
        bltu r1,4,sb1
        bgeu TYP,4,sb2
        mov TYP,r1
        call scale_d1
        li r0,5
        jmp emit_op
sb1:    bgeu TYP,4,ad_bad
        li r0,5
        jmp emit_op
sb2:    push r1                 ; the distance between two pointers
        li r0,5
        call op_simple
        pop r1
        beq r1,5,sb3
        gen SAR d0 TWO d0
sb3:    ret

; Multiply d1 by the size of what a pointer of type TYP points to
scale_d1:
        beq TYP,5,sb3
        gen SHL d1 TWO d1
        ret

op_divide:
        mov TYP,TWO
        gen DIVMODS d0 d1 d0 A
        ret
op_modulo:
        mov TYP,TWO
        gen DIVMODS d0 d1 A d0
        ret

; r0: 4 equality, 2 inverted, 1 swapped
op_compare:
        mov r3,r0
        and r1,r3,4
        jz r1,cp1
        push r3
        gen XOR d0 d1 d0
        pop r3
        li r2,0x07001300        ; JMPLT d0, ONE, T
        shl r0,DEP,16
        or r2,r2,r0
        jmp cp3
cp1:    li r2,0x0B000100        ; JMPLTS d0, d1, T
        and r1,r3,1
        jz r1,cp2
        li r2,0x0B010000        ; JMPLTS d1, d0, T
cp2:    li r0,0x010100
        mul r0,r0,DEP
        add r2,r2,r0
cp3:    and r3,r3,2

; d0 = 1 if the jump in r2 is taken, otherwise 0. The other way round if r3.
truth:
        mov TYP,TWO
        mov LV,ZERO
        push r2
        mov r4,r3
        jnz r4,tr1
        gen MOV A ONE LDI T
        jmp tr2
tr1:    gen MOV A ZERO LDI T
tr2:    add r0,OUT,11
        call word
        pop r0
        or r0,r0,12             ; jump to T
        call word
        jnz r4,tr3
        gen MOV A ZERO MOV d0 A
        ret
tr3:    gen MOV A ONE MOV d0 A
        ret

; Operator table: token; precedence, parameter, handler; code writer
OPERATORS:
        .word ';',0,0
        .word ')',0,0
        .word 44,0,0
        .word '=',0x01000000+assignment,0
        .word '+',0x0B000000+binary,op_add
        .word '-',0x0B000000+binary,op_subtract
        .word '<',0x09000000+binary,op_compare
        .word '*',0x0C080000+binary,op_simple
        .word 0x3D3D,0x08040000+binary,op_compare
        .word 0x213D,0x08060000+binary,op_compare
        .word '>',0x09010000+binary,op_compare
        .word 0x3C3D,0x09030000+binary,op_compare
        .word 0x3E3D,0x09020000+binary,op_compare
        .word 0x2626,0x04000000+logical_and,0
        .word 0x7C7C,0x03000000+logical_or,0
        .word '/',0x0C000000+binary,op_divide
        .word '%',0x0C000000+binary,op_modulo
        .word '&',0x070F0000+binary,op_simple
        .word '|',0x05100000+binary,op_simple
        .word '^',0x06110000+binary,op_simple
        .word 0x3C3C,0x0A0C0000+binary,op_simple
        .word 0x3E3E,0x0A0E0000+binary,op_simple
        .word '?',0x02000000+conditional,0
OPERATORS_END:

; --- Operands --------------------------------------------------------------

unary:
        bltu SP,STACK_LIMIT,un_complex
        li r0,UNARY
un1:    ld r1,r0
        jz r1,primary
        shr r2,r1,16
        beq r2,TOK,un2
        add r0,r0,4
        jmp un1
un2:    li r0,0xFFFF
        and r0,r1,r0
        push r0
        call next
        call unary
        pop r0
        jr r0
un_complex:
        error "this is nested too deeply"

; Token, code to run after its operand has been compiled
UNARY:  .word '-'<<16|un_minus,'!'<<16|un_not,'~'<<16|un_invert,'*'<<16|un_star
        .word '&'<<16|un_address,'+'<<16|un_plus
        .word 0x2B2B<<16|un_increment,0x2D2D<<16|un_decrement,0

un_minus:
        call rvalue
        mov TYP,TWO
        gen SUB ZERO d0 d0
        ret
un_plus:
        call rvalue
        mov TYP,TWO
        ret
un_invert:
        call rvalue
        mov TYP,TWO
        gen SUB ZERO d0 d0 DECR d0
        ret
un_not:
        call rvalue
        li r2,0x07001300        ; JMPLT d0, ONE, T
        shl r0,DEP,16
        or r2,r2,r0
        mov r3,ZERO
        jmp truth
un_star:
        call rvalue
        call need_pointer
        sub TYP,TYP,4
        mov LV,ONE
        ret
un_address:
        jz LV,ua1
        mov LV,ZERO
        add TYP,TYP,4
        ret
ua1:    error "this has no address"
un_increment:
        call need_lvalue
        call load_d1
        call increment_d1
        jmp un3
un_decrement:
        call need_lvalue
        call load_d1
        call decrement_d1
un3:    call store
        jmp assigned_value

need_pointer:
        bltu 3,TYP,sb3
        error "this is not a pointer or an array"

increment_d1:
        bltu TYP,6,in1
        gen ADD d1 FOUR d1
        ret
in1:    gen INC d1
        ret
decrement_d1:
        bltu TYP,6,de1
        gen SUB d1 FOUR d1
        ret
de1:    gen DECR d1
        ret

primary:
        mov LV,ZERO
        mov r4,TOK
        beq r4,T_NUMBER,pr_number
        beq r4,T_NAME,pr_name
        beq r4,T_STRING,pr_string
        beq r4,'(',pr_group
        error "expression expected"

pr_number:
        mov TYP,TWO
        mov r0,VAL
        call load_constant
        call next
        jmp postfix

pr_string:
        add r0,OUT,15           ; past this load and the jump over the text
        call load_constant
        mov r0,ZERO
        call jump
        push r0
        call string_data
        pop r0
        call patch
        li TYP,5
        jmp postfix

pr_group:
        call next
        bltu TOK,T_VOID,pg1
        bltu T_INT,TOK,pg1
        error "casts are not supported"
pg1:    mov r0,ONE
        call expr
        expect ')'
        jmp postfix

pr_name:
        jz SYM,pr_unknown
        add r0,SYM,S_TYPE
        ld TYP,r0
        add r0,SYM,S_KIND
        ld r0,r0
        shr r4,r0,8             ; kind
        bgeu r4,FUNCTION,call_function
        add r0,SYM,S_VALUE
        ld r0,r0
        call load_constant
        bltu r4,LOCAL,pv1
        gen ADD d0 FP d0
pv1:    and r4,r4,1             ; variables are odd, arrays even
        jz r4,pv2
        mov LV,ONE
        jmp pv3
pv2:    add TYP,TYP,4
pv3:    call next

; [index], ++ and -- after an operand
postfix:
        beq TOK,'[',px_index
        beq TOK,0x2B2B,px_increment
        beq TOK,0x2D2D,px_decrement
        ret
pr_unknown:
        error "unknown name \1"

px_index:
        call rvalue
        call need_pointer
        push TYP
        call next
        inc DEP
        call expression
        dec DEP
        expect ']'
        pop TYP
        call scale_d1
        gen ADD d0 d1 d0
        sub TYP,TYP,4
        mov LV,ONE
        jmp postfix

px_increment:
        call px_load
        call increment_d1
        jmp px1
px_decrement:
        call px_load
        call decrement_d1
px1:    call store
        stv OUT,RESULT
        gen MOV d0 d2
        stv OUT,RESULT_END
        mov LV,ZERO
        call next
        jmp postfix
px_load:
        call need_lvalue
        call load_d1
        gen MOV d2 d1
        ret

; Call the function SYM. Registers below d0 hold values still needed.
call_function:
        push SYM
        push DEP
        call next
        expect '('
        call save_registers
        push ZERO               ; arguments so far
        beq TOK,')',cf4
cf3:    call expression
        gen PUSH d0
        pop r0
        inc r0
        push r0
        bne TOK,',',cf4
        call next
        jmp cf3
cf4:    li r0,')'
        call expect
        pop r3                  ; arguments
        pop DEP
        pop r4                  ; symbol
        push r3
        add r0,r4,S_KIND
        ld r1,r0
        and r0,r1,255
        bne r0,r3,cf_count
        shr r1,r1,8
        push r1
        gen LDI T
        pop r1
        add r2,r4,S_VALUE
        ld r0,r2
        beq r1,FUNCTION,cf5
        st OUT,r2               ; not defined yet: add to its chain
cf5:    call word
        add r0,r4,S_TYPE
        ld TYP,r0
        gen CALL T
        pop r4
cf6:    jz r4,cf7
        gen POP A
        dec r4
        jmp cf6
cf7:    call restore_registers
        mov LV,ZERO
        jmp postfix
cf_count:
        add r0,r4,S_NAME
        ld r0,r0
        stv r0,NNAME
        error "wrong number of arguments for \1"

; Push the registers below d0 and start again at depth 0
save_registers:
        mov r4,ZERO
sr1:    bgeu r4,DEP,sr2
        li r0,0x1C00            ; PUSH r4
        call register_op
        inc r4
        jmp sr1
sr2:    mov DEP,ZERO
        ret

; Move the result from r0 to d0 and pop the registers below it
restore_registers:
        jz DEP,rr2
        gen MOV d0 r0
        mov r4,DEP
rr1:    dec r4
        li r0,0x1D00            ; POP r4
        call register_op
        jnz r4,rr1
rr2:    ret

; Write the two-byte instruction r0 + r4
register_op:
        bgeu OUT,LIM,out_of_memory
        add r0,r0,r4
        shl r0,r0,16
        st r0,OUT
        add OUT,OUT,2
        ret

; --- Statements ------------------------------------------------------------

statement:
        bltu SP,STACK_LIMIT,un_complex
        mov DEP,ZERO
        mov r4,TOK
        beq r4,'{',block
        beq r4,';',next
        bltu r4,T_VOID,simple_statement
        bgeu T_INT,r4,local_declaration
        beq r4,T_IF,if_statement
        beq r4,T_WHILE,while_statement
        beq r4,T_FOR,for_statement
        beq r4,T_RETURN,return_statement
        beq r4,T_BREAK,break_statement
        beq r4,T_CONTINUE,continue_statement

simple_statement:
        call expression_statement
semicolon:
        li r0,';'
        jmp expect

block:
        ldv r0,SYMP
        ldv r1,SCOPE
        ldv r2,FRAME
        push r0,r1,r2
        stv r0,SCOPE
        call next
        call statements
        pop r2,r1,r0
        stv r2,FRAME
        call close_scope
        jmp next                ; after the names are gone: it looks names up

; Statements up to a }
statements:
        beq TOK,'}',sm1
        jz TOK,sm2
        call statement
        jmp statements
sm2:    li r0,'}'
        jmp expect
sm1:    ret

; Forget symbols newer than r0. r1 is the scope to go back to.
close_scope:
        stv r0,SYMP
        stv r1,SCOPE
        sub LIM,r0,64
        ret

; ( expression ) -> r0 the jump taken when it is zero
condition:
        call next
        expect '('
        call expression
        expect ')'
        mov r0,ZERO
        jmp jump_if_zero

if_statement:
        call condition
        push r0
        call statement
        bne TOK,T_ELSE,if1
        call next
        mov r0,ZERO
        call jump
        pop r1
        push r0
        mov r0,r1
        call patch
        call statement
if1:    pop r0
        jmp patch

; Put the outer loop's state and this loop's start on the stack
loop_start:
        pop r4
        ldv r0,BREAKS
        ldv r1,CONTINUES
        push r0,r1
        stv ZERO,BREAKS
        stv ZERO,CONTINUES
        stv ZERO,RESULT_END
        push OUT
        jr r4

; Compile the loop's body, then bring the continues together
loop_body:
        ldv r0,LOOPS
        inc r0
        stv r0,LOOPS
        call statement
        ldv r0,LOOPS
        dec r0
        stv r0,LOOPS
        ldv r0,CONTINUES
        jmp patch

; Take what loop_start left on the stack
loop_end:
        pop r4
        pop r0
        call loop_back
        ldv r0,BREAKS
        call patch
        pop r1,r0
        stv r0,BREAKS
        stv r1,CONTINUES
        jr r4

while_statement:
        call loop_start
        call condition
        stv r0,BREAKS
        call loop_body
        call loop_end
        ret

; The third part of a for is read twice: skipped first, then compiled after the
; body.
for_statement:
        ldv r0,SYMP
        ldv r1,SCOPE
        ldv r2,FRAME
        push r0,r1,r2
        stv r0,SCOPE
        call next
        expect '('
        call for_first_part
        call loop_start
        beq TOK,';',fr1
        call expression
        mov r0,ZERO
        call jump_if_zero
        stv r0,BREAKS
fr1:    call semicolon
        call save_token
        mov r4,ZERO             ; find the closing )
fr2:    jz TOK,fr_open
        beq TOK,'(',fr3
        bne TOK,')',fr4
        jz r4,fr5
        sub r4,r4,2
fr3:    inc r4
fr4:    push r4
        call next
        pop r4
        jmp fr2
fr_open:
        expect ')'
fr5:    call next
        call loop_body
        call save_token
        add r4,SP,28
        call load_token
        mov DEP,ZERO
        beq TOK,')',fr6
        call expression_statement
        expect ')'
fr6:    mov r4,SP
        call load_token
        add SP,SP,56
        call loop_end
        pop r2,r1,r0
        stv r2,FRAME
        call close_scope
        bne TOK,T_NAME,fr7      ; this token was looked up with the loop's
        jmp lookup              ; own names still known
fr7:    ret

for_first_part:
        beq TOK,';',next
        bltu TOK,T_VOID,simple_statement
        bgeu T_INT,TOK,local_declaration
        jmp simple_statement

; Push the current token and reading position, 28 bytes
save_token:
        pop r4
        push TOK,VAL,SYM,POS
        ldv r0,LINE
        ldv r1,NHASH
        ldv r2,NNAME
        push r0,r1,r2
        jr r4
; Read them back from address r4
load_token:
        ld r2,r4
        add r4,r4,4
        ld r1,r4
        add r4,r4,4
        ld r0,r4
        stv r0,LINE
        stv r0,PLINE
        stv r1,NHASH
        stv r2,NNAME
        add r4,r4,4
        ld POS,r4
        add r4,r4,4
        ld SYM,r4
        add r4,r4,4
        ld VAL,r4
        add r4,r4,4
        ld TOK,r4
        ret

return_statement:
        call next
        beq TOK,';',rs2
        call expression
        ldv r0,FTYPE
        bne r0,1,rs2
        gen SHL d0 C24 d0 SHR d0 C24 d0
rs2:    gen LEAVE RET
        jmp semicolon

break_statement:
        call in_loop
        ldv r0,BREAKS
        call jump
        stv r0,BREAKS
        jmp bs1
continue_statement:
        call in_loop
        ldv r0,CONTINUES
        call jump
        stv r0,CONTINUES
bs1:    call next
        jmp semicolon
in_loop:
        ldv r0,LOOPS
        jnz r0,rs3
        error "this must be inside a loop"
rs3:    ret

; --- Declarations ----------------------------------------------------------

; Add a symbol for the last name read: r0 kind << 8 | parameters, r1 type,
; r2 value
add_symbol:
        ldv r4,SYMP
        sub r4,r4,S_SIZE
        stv r4,SYMP
        sub LIM,r4,64
        bgeu OUT,LIM,out_of_memory
        ldv r3,NHASH
        st r3,r4
        add r4,r4,4
        st r0,r4
        add r4,r4,4
        ldv r3,NNAME
        st r3,r4
        add r4,r4,4
        st r1,r4
        add r4,r4,4
        st r2,r4
        ret

; Require a name that is new in this block
new_name:
        bne TOK,T_NAME,nn2
new_symbol:
        jz SYM,rs3
        ldv r0,SYMP
        bltu SYM,r0,rs3         ; built-in functions can be redefined
        ldv r0,SCOPE
        bgeu SYM,r0,rs3
nn_again:
        error "\1 is already defined"
nn2:    error "name expected"

; The stars before a name: BASE -> TYP
pointers:
        ldv TYP,BASE
ps1:    bne TOK,'*',rs3
        jz TYP,ps2
        add TYP,TYP,4
        call next
        jmp ps1
ps2:    error "void pointers are not supported"

need_type:
        bltu TOK,T_VOID,nt1
        bltu T_INT,TOK,nt1
        sub r0,TOK,T_VOID
        stv r0,BASE
        jmp next
nt1:    error "type expected"

not_void:
        jnz TYP,rs3
        error "variables cannot be void"

; A number, with an optional minus -> r0
constant:
        mov r4,ZERO
        bne TOK,'-',co1
        call next
        mov r4,ONE
co1:    bne TOK,T_NUMBER,co3
        push r4
        push VAL
        call next
        pop r0
        pop r4
        jz r4,rs3
        sub r0,ZERO,r0
        ret
co3:    error "constant expected"

; Bytes in a value of type TYP -> r1
type_size:
        mov r1,ONE
        beq TYP,1,rs3
        li r1,4
        ret

; "[constant]", at the [ -> r0 bytes in an array of TYP
array_size:
        call next
        call constant
        bge 0,r0,as_bad
        blt 0xFFFF,r0,as_bad
        push r0
        expect ']'
        call type_size
        pop r0
        mul r0,r0,r1
        ret
as_bad: error "bad array size"

local_declaration:
        call need_type
lo1:    call pointers
        call not_void
        call new_name
        li r0,LOCAL<<8
        mov r1,TYP
        mov r2,ZERO
        call add_symbol
        call next
        call type_size
        mov r0,r1
        mov r4,ZERO             ; not an array
        bne TOK,'[',lo2
        call array_size
        ldv r1,SYMP
        add r1,r1,S_KIND
        li r2,LOCAL_ARRAY<<8
        st r2,r1
        mov r4,ONE
lo2:    ldv r1,FRAME
        add r1,r1,r0
        bltu 0xFFFF,r1,out_of_memory
        stv r1,FRAME
        ldv r2,FRAME_MAX
        bgeu r2,r1,lo3
        stv r1,FRAME_MAX
lo3:    sub r1,ZERO,r1
        ldv r2,SYMP
        add r2,r2,S_VALUE
        st r1,r2
        bne TOK,'=',lo4
        jnz r4,lo_bad
        push TYP
        mov r0,r1
        call load_constant
        gen ADD d0 FP d0
        call next
        inc DEP
        call expression
        dec DEP
        pop TYP
        call store
lo4:    bne TOK,',',semicolon
        call next
        jmp lo1
lo_bad: error "only global arrays can have initial values"

; Everything outside functions
top_level:
        jz TOK,finish
        beq TOK,'#',define
        call need_type
tp1:    call pointers
        bne TOK,T_NAME,nn2
        ldv r0,NHASH
        ldv r1,NNAME
        push r0,r1,SYM
        call next
        pop SYM,r1,r0
        stv r0,NHASH
        stv r1,NNAME
        beq TOK,'(',function
        call not_void
        call new_symbol
        li r0,GLOBAL<<8
        mov r1,TYP
        mov r2,OUT
        call add_symbol
        call global_data
        beq TOK,',',tp2
        call semicolon
        jmp top_level
tp2:    call next
        jmp tp1

; Reserve and fill the newest symbol's memory
global_data:
        beq TOK,'[',gd_array
        call type_size
        bne TOK,'=',fill
        call next
        bne TOK,T_STRING,global_value
        bne TYP,5,co3
        add r0,OUT,4            ; char *s = "..."
        call word
        jmp string_data

; One constant of type TYP
global_value:
        call constant
        beq TYP,1,byte
        jmp word

gd_array:
        ldv r1,SYMP
        add r1,r1,S_KIND
        li r2,GLOBAL_ARRAY<<8
        st r2,r1
        ldb r0,POS              ; "[]" takes its size from the values
        bne r0,']',ga1
        call next
        call next
        bne TOK,'=',ga_size
        mov r0,ZERO
        jmp ga2
ga_size:
        error "array size expected"
ga1:    call array_size
        mov r1,r0
        bne TOK,'=',fill
ga2:    push r0
        push OUT
        call next
        bne TOK,T_STRING,ga3
        bne TYP,1,co3
        call string_data
        jmp ga5
ga3:    li r0,'{'
        call expect
ga4:    call global_value
        bne TOK,',',ga6
        call next
        bne TOK,'}',ga4
ga6:    li r0,'}'
        call expect
ga5:    pop r2
        pop r0
        jz r0,rs3
        sub r1,OUT,r2           ; used
        bltu r0,r1,ga7
        sub r1,r0,r1
        jmp fill
ga7:    error "too many values"

; Write r1 zero bytes
fill:
        add r1,r1,OUT
        bgeu r1,LIM,out_of_memory
fi1:    bgeu OUT,r1,fi2
        st ZERO,OUT
        add OUT,OUT,4
        jmp fi1
fi2:    mov OUT,r1
        ret

define:
        call next
        ldv r0,NHASH
        bne TOK,T_NAME,df_bad
        bne r0,H("define"),df_bad
        call next
        call new_name
        ldv r0,NHASH
        ldv r1,NNAME
        push r0,r1
        call next
        call constant
        mov r2,r0
        pop r1,r0
        stv r0,NHASH
        stv r1,NNAME
        li r0,DEFINE<<8
        li r1,2
        call add_symbol
        jmp top_level
df_bad: error "only #define is supported"

; TYP, the last name and SYM describe the function. TOK is its (.
function:
        stv TYP,FTYPE
        mov r4,ONE              ; new
        jz SYM,fn1
        ldv r0,SYMP
        bltu SYM,r0,fn1
        add r0,SYM,S_KIND
        ld r0,r0
        shr r0,r0,8
        bne r0,PROTOTYPE,nn_again
        mov r4,ZERO
        stv SYM,FSYM
        jmp fn2
fn1:    li r0,PROTOTYPE<<8
        mov r1,TYP
        mov r2,ZERO
        call add_symbol
        mov r4,ONE
        ldv r0,SYMP
        stv r0,FSYM
fn2:    stv r4,FNEW
        ldv r0,SYMP
        push r0
        stv r0,SCOPE
        stv ZERO,PARAMS
        call next
        beq TOK,')',fn8
fn3:    call need_type
        call pointers
        jnz TYP,fn4
        ldv r0,PARAMS           ; (void)
        jnz r0,fn4
        beq TOK,')',fn8
fn4:    call not_void
        bne TOK,T_NAME,fn5
        call new_name
        call add_parameter
        call next
        jmp fn6
fn5:    stv ZERO,NHASH          ; a prototype can leave names out
        stv ZERO,NNAME
        call add_parameter
fn6:    bne TOK,'[',fn7
        ldv r0,SYMP             ; an array parameter is a pointer
        add r0,r0,S_TYPE
        add r1,TYP,4
        st r1,r0
        call next
        beq TOK,']',fn9
        call constant
fn9:    li r0,']'
        call expect
fn7:    ldv r0,PARAMS
        inc r0
        stv r0,PARAMS
        bne TOK,',',fn8
        call next
        jmp fn3
fn8:    li r0,')'
        call expect

        ldv r3,PARAMS
        bltu 255,r3,fn_match
        ldv r4,FSYM
        add r4,r4,S_KIND
        ldv r0,FNEW
        jnz r0,fn10
        ld r0,r4
        and r0,r0,255
        beq r0,r3,fn11
fn_match:
        error "parameters do not match"
fn10:   add r0,r3,PROTOTYPE<<8
        st r0,r4

fn11:   ldv r0,SYMP             ; place the parameters, last one first
        li r1,8
fn12:   jz r3,fn14
        add r2,r0,S_TYPE
        ld r2,r2
        mov r4,r1
        bne r2,1,fn13
        add r4,r1,3             ; a char is the low byte of its word
fn13:   add r2,r0,S_VALUE
        st r4,r2
        add r0,r0,S_SIZE
        add r1,r1,4
        dec r3
        jmp fn12

fn14:   bne TOK,';',fn15
        call fn_end
        call next
        jmp top_level

fn15:   li r0,'{'
        bne TOK,r0,ex1
        ldv r4,FSYM
        add r1,r4,S_KIND
        ldv r0,PARAMS
        add r0,r0,FUNCTION<<8
        st r0,r1
        add r4,r4,S_VALUE
        ld r0,r4
        call patch
        st OUT,r4
        gen LDI A
        push OUT                ; the frame size, filled in at the end
        mov r0,ZERO
        call word
        gen ENTER A
        stv ZERO,FRAME
        stv ZERO,FRAME_MAX
        call next
        call statements
        gen LEAVE RET
        pop r1
        ldv r0,FRAME_MAX
        st r0,r1
        call fn_end
        call next
        jmp top_level

; Forget the parameters
fn_end:
        pop r4
        pop r0
        li r1,SYMBOLS_TOP
        push r4
        jmp close_scope

add_parameter:
        li r0,LOCAL<<8
        mov r1,TYP
        mov r2,ZERO
        jmp add_symbol

; --- Finishing and running -------------------------------------------------

finish:
        ldv r4,SYMP
fs1:    bgeu r4,SYMBOLS_TOP,fs3
        add r0,r4,S_KIND
        ld r0,r0
        shr r0,r0,8
        bne r0,PROTOTYPE,fs2
        add r0,r4,S_VALUE
        ld r0,r0
        jz r0,fs2
        add r0,r4,S_NAME
        ld r0,r0
        stv r0,NNAME
        print "function not defined: "
        call print_name
        call newline
        jmp prompt
fs2:    add r4,r4,S_SIZE
        jmp fs1

fs3:    li r0,H("main")
        stv r0,NHASH
        li r0,MAIN<<8|4
        stv r0,NNAME
        call lookup
        jz SYM,fs_main
        add r0,SYM,S_KIND
        ld r0,r0
        bne r0,FUNCTION<<8,fs_main
        add r0,SYM,S_VALUE
        ld r0,r0

        li CTRL,0x14
        li CKEY,0x21
        li STOP,stop
        mov FP,ZERO
        li SP,STACK_TOP
        callr r0
        jr STOP
fs_main:
        print "int main() is missing\n"
        jmp prompt

MAIN:   .asciz "main"
CLASSES:
        .table CLASSES

BUILTINS:
        .sym int KEYWORD 0 0 T_INT
        .sym char KEYWORD 0 0 T_VOID+1
        .sym if KEYWORD 0 0 T_IF
        .sym else KEYWORD 0 0 T_ELSE
        .sym while KEYWORD 0 0 T_WHILE
        .sym for KEYWORD 0 0 T_FOR
        .sym return KEYWORD 0 0 T_RETURN
        .sym break KEYWORD 0 0 T_BREAK
        .sym continue KEYWORD 0 0 T_CONTINUE
        .sym void KEYWORD 0 0 T_VOID
        .sym putchar FUNCTION 1 2 rt_putchar
        .sym puts FUNCTION 1 2 rt_puts
        .sym putnum FUNCTION 1 2 rt_putnum
        .sym getchar FUNCTION 0 2 getkey
        .sym gets FUNCTION 2 2 rt_gets
        .sym keydown FUNCTION 1 2 rt_keydown
        .sym serial_read FUNCTION 0 2 rt_serial_read
        .sym serial_write FUNCTION 1 2 rt_serial_write
        .sym millis FUNCTION 0 2 rt_millis
        .sym exit FUNCTION 0 0 stop
        .sym do KEYWORD 0 0 T_UNSUPPORTED
        .sym switch KEYWORD 0 0 T_UNSUPPORTED
        .sym case KEYWORD 0 0 T_UNSUPPORTED
        .sym struct KEYWORD 0 0 T_UNSUPPORTED
        .sym union KEYWORD 0 0 T_UNSUPPORTED
        .sym enum KEYWORD 0 0 T_UNSUPPORTED
        .sym typedef KEYWORD 0 0 T_UNSUPPORTED
        .sym sizeof KEYWORD 0 0 T_UNSUPPORTED
        .sym goto KEYWORD 0 0 T_UNSUPPORTED
        .sym unsigned KEYWORD 0 0 T_UNSUPPORTED
        .sym float KEYWORD 0 0 T_UNSUPPORTED
        .sym double KEYWORD 0 0 T_UNSUPPORTED
        .sym long KEYWORD 0 0 T_UNSUPPORTED
        .sym short KEYWORD 0 0 T_UNSUPPORTED
        .sym static KEYWORD 0 0 T_UNSUPPORTED
        .sym const KEYWORD 0 0 T_UNSUPPORTED
BUILTINS_END:
        .names
