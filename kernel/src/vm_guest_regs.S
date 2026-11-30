/**
 * @file vm_guest_regs.S
 * @brief Built-in register-integrity guest for `VM REGS` (kernel/src/vm_cmd.c)
 *
 * VM VEC checks what the world switch carries for the vector state;
 * this one does the same for the GPR half. It fills x0..x30 with their
 * own numbers (x20 excepted: it holds the doorbell address instead),
 * parks SP at the top of guest RAM, and stores to a doorbell IPA no
 * device claims: what the host dumps at that exit is the context the
 * switch just saved, and after it steps the PC and re-enters, the
 * guest checks every value again - SP included - so both halves of the
 * switch are asserted, not assumed. The verify is inline because a bl
 * would clobber x30 before its check; mismatches are named once the
 * UART pointer is back in x20.
 *
 * Same conventions as the fault guest: copied into guest RAM at a
 * 2MB-aligned IPA, position-independent (adr only), runs at guest EL1
 * with the MMU off, no interrupts. puts/put_hex64/put_dec2 are leaves
 * (no stack).
 */

.section ".rodata.vm_guest", "a"
.balign 2048

/* xN = N. The immediates arrive pre-prefixed (#0..#30): a bare #N in
 * the macro would be cpp's stringize, and movz wanted an integer, not
 * "0" (VM VEC hit that first). */
#define GPR_FILL(imm, num) \
    movz    x##num, imm ;

/* cmp xN, #N; on a mismatch, name it: x9 = the number, x10 = the
 * actual value. The value moves first so the site also works when the
 * bad register is x9 or x10 itself. */
#define GPR_CHECK(imm, num) \
    cmp     x##num, imm ; \
    b.eq    1f ; \
    mov     x10, x##num ; \
    movz    x9, imm ; \
    b       gpr_bad ; \
1:  ;

/* The checks skip x20: it aims the doorbell, and its check below
 * compares against the doorbell, not its number. */
#define FOR_X0_30(M) M(#0, 0)  M(#1, 1)  M(#2, 2)  M(#3, 3)  M(#4, 4) \
                     M(#5, 5)  M(#6, 6)  M(#7, 7)  M(#8, 8)  M(#9, 9) \
                     M(#10, 10) M(#11, 11) M(#12, 12) M(#13, 13) \
                     M(#14, 14) M(#15, 15) M(#16, 16) M(#17, 17) \
                     M(#18, 18) M(#19, 19) M(#20, 20) M(#21, 21) \
                     M(#22, 22) M(#23, 23) M(#24, 24) M(#25, 25) \
                     M(#26, 26) M(#27, 27) M(#28, 28) M(#29, 29) \
                     M(#30, 30)
#define FOR_X_BUT_20(M) M(#0, 0)  M(#1, 1)  M(#2, 2)  M(#3, 3)  M(#4, 4) \
                     M(#5, 5)  M(#6, 6)  M(#7, 7)  M(#8, 8)  M(#9, 9) \
                     M(#10, 10) M(#11, 11) M(#12, 12) M(#13, 13) \
                     M(#14, 14) M(#15, 15) M(#16, 16) M(#17, 17) \
                     M(#18, 18) M(#19, 19) \
                     M(#21, 21) M(#22, 22) M(#23, 23) M(#24, 24) \
                     M(#25, 25) M(#26, 26) M(#27, 27) M(#28, 28) \
                     M(#29, 29) M(#30, 30)

.global vm_guest_regs_start
vm_guest_regs_start:
    b       guest_main

/* Main: no interrupts, no stack (the helpers are leaves). */
.balign 128
guest_main:
    movz    x20, #0x0900, lsl #16   /* PL011, for the announce */
    movz    x0, #0x4020, lsl #16    /* top of the 2MB of guest RAM */
    mov     sp, x0                  /* parked where the dump can name it */

    adr     x1, msg_fill
    bl      puts
    adr     x1, msg_at
    bl      puts
    adr     x1, doorbell_here
    bl      put_hex64
    adr     x1, msg_crlf
    bl      puts

    FOR_X0_30(GPR_FILL)             /* xN = N */
    movz    x20, #0xD00D, lsl #16   /* the exception: x20 aims the doorbell */
doorbell_here:
    str     x0, [x20]               /* exit: the host dumps, steps, re-enters */

    /* Verify inline - a bl here would clobber x30 before its check. */
    FOR_X_BUT_20(GPR_CHECK)
    movz    x9, #0xD00D, lsl #16
    cmp     x20, x9
    b.eq    1f
    mov     x10, x20
    movz    x9, #20
    b       gpr_bad
1:  mov     x9, sp
    movz    x10, #0x4020, lsl #16
    cmp     x9, x10
    b.eq    2f
    mov     x10, x9
    movz    x9, #99                 /* 99 names the sp in the report */
    b       gpr_bad
2:  movz    x20, #0x0900, lsl #16   /* the PL011 back, for the report */
    adr     x1, msg_ok
    bl      puts

    movz    x0, #0x8400, lsl #16
    movk    x0, #0x0008             /* PSCI SYSTEM_OFF */
    hvc     #0
3:  wfi
    b       3b                      /* not reached */

/* x9 = register number, x10 = actual value. Only reachable after the
 * verify, so the calls here can clobber anything. */
gpr_bad:
    movz    x20, #0x0900, lsl #16
    adr     x1, msg_bad_reg
    bl      puts                    /* "  MISMATCH x" */
    mov     x1, x9
    bl      put_dec2
    adr     x1, msg_bad_got
    bl      puts                    /* " got 0x" */
    mov     x1, x10
    bl      put_hex64
    adr     x1, msg_crlf
    bl      puts
4:  wfi
    b       4b                      /* the smoke's check_not MISMATCH sees it */

/* x1 = NUL-terminated string -> PL011 DR (x20). Clobbers x1, w3. */
puts:
    ldrb    w3, [x1], #1
    cbz     w3, 1f
    strb    w3, [x20]
    b       puts
1:  ret

/* x1 = 64-bit value -> 16 uppercase hex digits on the PL011. Clobbers
 * x1, x2, w3 - same shape as the host's put_hex64, so the two lines
 * read identically. */
put_hex64:
    mov     x2, #60
1:  lsr     x3, x1, x2
    and     x3, x3, #0xF
    cmp     x3, #10
    b.lo    2f
    add     w3, w3, #('A' - 10)
    b       3f
2:  add     w3, w3, #'0'
3:  strb    w3, [x20]
    subs    x2, x2, #4
    b.pl    1b
    ret

/* x1 = 0..99 -> decimal on the PL011 (x20 = DR). Clobbers x1, x2, w3. */
put_dec2:
    mov     x3, #10
    udiv    x2, x1, x3              /* tens */
    msub    x1, x2, x3, x1          /* ones */
    cbz     x2, 1f
    add     w3, w2, #'0'
    strb    w3, [x20]
1:  add     w3, w1, #'0'
    strb    w3, [x20]
    ret

msg_fill:
    .asciz  "  Regs guest: x0..x30 = their own numbers, sp = stack top\r\n"
msg_at:
    .asciz  "  doorbell will be at PC 0x"
msg_ok:
    .asciz  "  GPR check: 31/31 registers intact\r\n"
msg_bad_reg:
    .asciz  "  MISMATCH x"
msg_bad_got:
    .asciz  " got 0x"
msg_crlf:
    .asciz  "\r\n"
    .balign 4
.global vm_guest_regs_end
vm_guest_regs_end:
