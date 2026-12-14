; Start-up, the command prompt and the numbered-line editor.
;
; Source lines are stored in order from SOURCE:
;   2 bytes line number, 1 byte text length, text, 0
; A line number of 0 ends the program. SRCEND points at it.

.equ IMAGE_END 0x3E00           ; variables follow the image
.equ VARS IMAGE_END
.equ MAGIC 0x4010               ; "MPC", 0. The boot memory test writes to 0x4000.
.equ MAGIC_WORD 0x4D504300
.equ SOURCE MAGIC+4
.equ SOURCE_LIMIT 0x7FF8        ; leaves room for 32-bit accesses past the end
.equ STACK_TOP 0x10000
.equ LINE_MAX 95                ; characters that can be typed on a line
.equ TEXT_MAX 100               ; renum can make an edited line a little longer

.var SRCEND
.var LINEBUF 108

start:
        ldi_constants
        li SP,STACK_TOP
        call keyboard_start
        call check_source
        print "\nMPC C\n"

prompt:
        li SP,STACK_TOP
        print "> "
        mov r0,ZERO
edit_line:                      ; r0: characters already in LINEBUF
        li r1,LINEBUF
        li r2,LINE_MAX
        call readline
        li r8,LINEBUF
        call skip_spaces
        jz r0,prompt
        call is_digit
        jnz r1,numbered_line

        match "list"
        jnz r0,list
        match "run"
        jnz r0,run
        match "edit"
        jnz r0,edit
        match "renum"
        jnz r0,renum
        match "new"
        jnz r0,new
usage:
        print "Type a numbered line, or: run  list  list 10-50  edit 10  renum  new\n"
        jmp prompt

bad_number:
        print "Line numbers are 1 to 65535\n"
        jmp prompt

run:
        call end_of_command
        jmp compile

; --- Commands --------------------------------------------------------------

new:
        call end_of_command
        print "Erase the program? (y) "
        call getkey
        push r0
        call putch
        call newline
        pop r0
        or r0,r0,32
        bne r0,'y',prompt
        call erase
        jmp prompt

renum:
        call end_of_command
        li r1,SOURCE
        mov r2,ZERO             ; new number
        li r6,16
renum1: ld r3,r1
        shr r4,r3,r6
        jz r4,prompt
        add r2,r2,10
        li r5,0xFFFF
        and r5,r3,r5
        shl r4,r2,r6
        or r5,r5,r4
        st r5,r1
        call line_size
        add r1,r1,r3
        jmp renum1

list:
        call skip_spaces
        li r6,1                 ; first
        li r7,65535             ; last
        jz r0,list2
        call line_number
        mov r6,r2
        mov r7,r2
        call skip_spaces
        bne r0,'-',list1
        inc r8
        li r7,65535
        call skip_spaces
        jz r0,list2
        call line_number
        mov r7,r2
list1:  call end_of_command
list2:  mov r2,r6
        call find_line
list3:  ld r0,r1
        shr r0,r0,16
        jz r0,prompt
        bltu r7,r0,prompt
        push r1
        call putdec
        pop r1
        add r8,r1,3
list4:  ldb r0,r8
        inc r8
        jz r0,list5
        serout r0
        jmp list4
list5:  mov r1,r8
        call newline
        jmp list3

edit:
        call skip_spaces
        call line_number
        call end_of_command
        call find_line
        ld r0,r1
        shr r0,r0,16
        bne r0,r2,no_line
        li r3,LINEBUF
        push ZERO               ; digits are pushed last to first
edit1:  divmodu_10
        add r4,r4,'0'
        push r4
        jnz r0,edit1
edit2:  pop r4
        jz r4,edit3
        stb r4,r3
        inc r3
        jmp edit2
edit3:  add r1,r1,3
edit4:  ldb r4,r1
        jz r4,edit5
        stb r4,r3
        inc r1
        inc r3
        jmp edit4
edit5:  print "> "
        li r0,LINEBUF
        sub r0,r3,r0
        jmp edit_line
no_line:
        print "No such line\n"
        jmp prompt

; --- Changing lines --------------------------------------------------------

numbered_line:
        call line_number        ; r2 number, r8 text
        mov r3,r8               ; find the text's end without trailing spaces
        mov r4,r8
nl1:    ldb r0,r3
        jz r0,nl2
        inc r3
        beq r0,' ',nl1
        mov r4,r3
        jmp nl1
nl2:    sub r4,r4,r8            ; r4 length
        call find_line          ; r1 place in the program
        ld r0,r1
        shr r0,r0,16
        mov r5,ZERO             ; r5 size of the line being replaced
        bne r0,r2,nl3
        push r2
        call line_size
        pop r2
        mov r5,r3
nl3:    mov r6,ZERO             ; r6 size of the new line
        jz r4,nl4
        add r6,r4,4
nl4:    ldv r0,SRCEND
        sub r0,r0,r5
        add r0,r0,r6
        bltu r0,SOURCE_LIMIT,nl5
        print "Source memory is full\n"
        jmp prompt
nl5:    stv r0,SRCEND
        sub r3,r0,r6
        add r3,r3,r5
        add r3,r3,2             ; r3 end of the old program
        jz r5,nl7
        add r0,r1,r5            ; close the gap, copying upwards
        mov r7,r1
nl6:    ld r9,r0
        st r9,r7
        add r0,r0,4
        add r7,r7,4
        bltu r0,r3,nl6
        sub r3,r3,r5
nl7:    jz r6,prompt
nl8:    sub r3,r3,4             ; open a gap, copying downwards
        ld r9,r3
        add r7,r3,r6
        st r9,r7
        bltu r1,r3,nl8
        shl r0,r2,16            ; number, length
        shl r7,r4,8
        or r0,r0,r7
        ld r7,r1
        and r7,r7,255
        or r0,r0,r7
        st r0,r1
        add r1,r1,3
        add r4,r4,r8
nl9:    ldb r0,r8
        stb r0,r1
        inc r1
        inc r8
        bltu r8,r4,nl9
        mov r0,ZERO
        stb r0,r1
        jmp prompt

; r2 number -> r1 first line numbered r2 or above, or the program's end.
; Uses r0, r3.
find_line:
        li r1,SOURCE
fl1:    ld r0,r1
        shr r0,r0,16
        jz r0,fl2
        bgeu r0,r2,fl2
        call line_size
        add r1,r1,r3
        jmp fl1
fl2:    ret

; r1 line -> r3 its size in memory
line_size:
        add r3,r1,2
        ldb r3,r3
        add r3,r3,4
        ret

; Keep the source left in SRAM by a HALT or a reset, if it is intact.
check_source:
        ldv r0,MAGIC
        bne r0,MAGIC_WORD,erase
        li r1,SOURCE
        mov r2,ZERO             ; last line number
cs1:    ld r0,r1
        shr r3,r0,16
        jz r3,cs4
        bgeu r2,r3,erase
        mov r2,r3
        shr r3,r0,8
        and r3,r3,255
        jz r3,erase
        bltu TEXT_MAX,r3,erase
        add r1,r1,3
cs2:    ldb r0,r1
        bltu r0,32,erase
        bltu 126,r0,erase
        inc r1
        dec r3
        jnz r3,cs2
        ldb r0,r1
        jnz r0,erase
        inc r1
        bltu r1,SOURCE_LIMIT,cs1
erase:
        li r0,MAGIC_WORD
        stv r0,MAGIC
        li r1,SOURCE
        st ZERO,r1
cs4:    stv r1,SRCEND
        ret

; --- Reading the command line ----------------------------------------------

; r8 text -> r8 past spaces, r0 the character there
skip_spaces:
        ldb r0,r8
        bne r0,' ',ss1
        inc r8
        jmp skip_spaces
ss1:    ret

; r0 character -> r1 nonzero for a digit
is_digit:
        mov r1,ZERO
        bltu r0,'0',ss1
        bltu '9',r0,ss1
        inc r1
        ret

; r8 text -> r2 line number, r8 past it. Uses r0, r1.
line_number:
        ldb r0,r8
        call is_digit
        jz r1,usage
        mov r2,ZERO
ln1:    mul r2,r2,10
        sub r0,r0,'0'
        add r2,r2,r0
        bltu 65535,r2,bad_number
        inc r8
        ldb r0,r8
        call is_digit
        jnz r1,ln1
        jz r2,bad_number
        ret

end_of_command:
        call skip_spaces
        jnz r0,usage
        ret

; Compare r8 with the text after the call -> r0 nonzero and r8 past it if equal
match:
        pop r1
        mov r2,r8
        mov r0,ONE
mt1:    ldb r3,r1
        inc r1
        jz r3,mt2
        ldb r4,r2
        inc r2
        beq r3,r4,mt1
        mov r0,ZERO
        jmp mt1
mt2:    jz r0,mt3
        ldb r4,r2               ; "listing" is not "list"
        or r4,r4,32
        bgeu r4,'a',mt4
        mov r8,r2
mt3:    jr r1
mt4:    mov r0,ZERO
        jr r1
