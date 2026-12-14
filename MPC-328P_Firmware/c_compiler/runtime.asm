; Built-in functions. Arguments are on the stack above the return address, last
; one first. The result is in r0. Everything but SP, FP and r13 to r21 may change.

rt_putchar:
        add r0,SP,4
        ld r0,r0
        jmp putch

rt_puts:
        add r1,SP,4
        ld r1,r1
        call put_string
        jmp newline

rt_putnum:
        add r0,SP,4
        ld r0,r0
        jmp putdec

rt_gets:
        add r0,SP,4
        ld r2,r0                ; size
        add r0,r0,4
        ld r1,r0                ; buffer
        mov r0,ZERO
        blt r2,1,rt_ret
        dec r2
        jmp readline

rt_keydown:
        add r0,SP,4
        ld r0,r0
        kbhdn r0,r0
rt_ret: ret

rt_serial_read:
        serin r0
        ret

rt_serial_write:
        add r0,SP,4
        ld r0,r0
        serout r0
        ret

rt_millis:
        millis r0
        ret

; Print the text at r1. Uses r0, r1.
put_string:
        ldb r0,r1
        inc r1
        jz r0,rt_ret
        call putch
        jmp put_string
