; Keyboard text from KBHDN, line input and basic output.
;
; KEYS has a word per key: PS/2 code (16 bits), character, shifted character.
; KEYSEEN has the number of the last scan that found each key held. A key held
; now but not in the scan before is a new press. Keys pressed together are
; returned by separate scans, because only the returned one is marked as seen.

.equ KEY_REPEAT_DELAY 500       ; milliseconds
.equ KEY_REPEAT 50

.var SCAN
.var REPKEY
.var REPTIME
.var KEYSEEN KEYS_SIZE
.var RBUF
.var RMAX
.var RLEN

; Keys held while a program starts or ends must not type anything.
keyboard_start:
        li r0,1
        stv r0,SCAN
        stv ZERO,REPKEY
        li r1,KEYSEEN
        li r2,KEYSEEN+KEYS_SIZE
ks1:    st ZERO,r1
        add r1,r1,4
        bltu r1,r2,ks1
ks2:    call scan_keys
        jnz r0,ks2
        ret

; Wait for a key -> r0 its character. Ctrl+C ends the program.
; Uses r0 to r9.
getkey:
        call scan_keys
        jz r0,getkey
        li A,0x14
        kbhdn A,A
        jz A,gk1
        or r0,r0,32
        bne r0,'c',getkey       ; no other Ctrl combinations
stop:
        halt
gk1:    ret

; One look at every key -> r0 character, or 0. Kept short: the loop runs from
; the 256-byte instruction cache.
scan_keys:
        ldv r9,SCAN
        inc r9
        stv r9,SCAN
        li A,0x12
        kbhdn r5,A
        li A,0x59
        kbhdn B,A
        or r5,r5,B              ; r5 shifted
        mov r0,ZERO
        li r1,KEYS
        li r2,KEYS+KEYS_SIZE
        li r3,sk1
        li r4,sk_held
        li r6,16
sk1:    ld r7,r1
        shr r8,r7,r6
        kbhdn A,r8
        jmpnz A,r4
sk2:    add r1,r1,FOUR
        jmplt r1,r2,r3
        ret
sk_held:
        add r8,r1,KEYSEEN-KEYS
        ld A,r8
        st r9,r8
        inc A
        bne A,r9,sk_new
        jnz r0,sk2              ; held since the last scan: repeat it?
        ldv B,REPKEY
        xor B,B,r1
        jnz B,sk2
        millis A
        ldv B,REPTIME
        sub B,A,B
        blt B,ZERO,sk2
        add A,A,KEY_REPEAT
        jmp sk_take
sk_new:
        jz r0,sk3
        st ZERO,r8              ; one at a time: leave it for the next scan
        jmp sk2
sk3:    stv r1,REPKEY
        millis A
        add A,A,KEY_REPEAT_DELAY
sk_take:
        stv A,REPTIME
        mov r0,r7
        jnz r5,sk4
        shr r0,r0,8
sk4:    and r0,r0,255
        jmp sk2

KEYS:   .table KEYS

; Edit a line. r0 characters already in it, r1 buffer, r2 most characters.
; -> r0 length. Escape abandons the line and returns 0.
readline:
        stv r1,RBUF
        stv r2,RMAX
        stv r0,RLEN
        jz r0,rl1
        mov r3,r0
rl0:    ldb r0,r1
        serout r0
        inc r1
        dec r3
        jnz r3,rl0
rl1:    call getkey
        ldv r1,RBUF
        ldv r2,RLEN
        add r1,r1,r2
        beq r0,10,rl_enter
        beq r0,8,rl_back
        beq r0,27,rl_escape
        bltu r0,32,rl1
        ldv r3,RMAX
        bgeu r2,r3,rl_full
        stb r0,r1
        serout r0
        inc r2
rl2:    stv r2,RLEN
        jmp rl1
rl_full:
        li r0,7
        serout r0
        jmp rl1
rl_back:
        jz r2,rl1
        dec r2
        push r2
        print "\b \b"
        pop r2
        jmp rl2
rl_escape:
        sub r1,r1,r2
        mov r2,ZERO
rl_enter:
        mov r0,ZERO
        stb r0,r1
        call newline
        mov r0,r2
        ret

; --- Output ----------------------------------------------------------------

newline:
        li r0,10
; Send r0, with a carriage return before each new line. Uses A, B.
putch:
        bne r0,10,pc1
        li A,13
        serout A
pc1:    serout r0
        ret

; Print the text after the call. Uses r0, r1.
print_inline:
        pop r1
pi1:    ldb r0,r1
        inc r1
        jz r0,pi2
        call putch
        jmp pi1
pi2:    jr r1

; Print r0 as a signed number. Uses r0, r3, r4.
putdec:
        bge r0,0,pd0
        li r3,'-'
        serout r3
        sub r0,ZERO,r0
pd0:    push ZERO
pd1:    divmodu_10
        add r4,r4,'0'
        push r4
        jnz r0,pd1
pd2:    pop r4
        jz r4,pd3
        serout r4
        jmp pd2
pd3:    ret
