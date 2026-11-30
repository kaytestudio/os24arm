/**
 * @file vm_guest_soak.S
 * @brief Built-in soak guest for `VM SOAK` (kernel/src/vm_cmd.c)
 *
 * VM REGS and VM SYS prove one doorbell round trip each; switch bugs
 * classically show up in steady state instead - context slots reused
 * across runs, the mmio_pending/complete_mmio machinery cycling, state
 * leaking from the previous round. This guest rings the doorbell 100
 * times and verifies everything after every trip: the fixed pattern
 * from the regs guest (x2..x30 = their own numbers, x20/21 excepted,
 * sp = stack top), plus x0/x1 = the round number and round number +
 * 0x100. The counter lives in guest RAM, so the round-varying values
 * both differ every round - a switch that leaks the previous round's
 * state fails round 2 - and their survival across the exit proves the
 * guest's own RAM again. The host answers the soak doorbell silently
 * (no dump: 100 dumps would flood the console); the guest is its own
 * witness, and the smoke asserts the 100/100 line and no MISMATCH.
 *
 * The round counter sits at 0x40000F00: past the loaded image, inside
 * the 2MB of guest RAM, addressed absolutely (movz) like the doorbell
 * and the UART - guests always run at TEST_RAM_IPA.
 *
 * Unlike the regs guest, the helpers may clobber GPRs freely: the GPR
 * half is VM REGS's job, so bl is allowed outside the verify macros
 * (which scratch only x1/x2/x3). Same conventions otherwise: copied
 * into guest RAM at a 2MB-aligned IPA, position-independent (adr for
 * code), guest EL1 with the MMU off, no interrupts, leaf helpers.
 */

#define SOAK_ROUNDS   100

.section ".rodata.vm_guest", "a"
.balign 2048

/* xN = N. The immediates arrive pre-prefixed (#2..#30): a bare #N in
 * the macro would be cpp's stringize (VM VEC hit that first). The fill
 * skips x0/x1 (round values), x20/x22 (the doorbell and counter
 * pointers) and x21 (round counter, verified against RAM); the checks
 * also skip x2/x3 - they are the verify's scratch and are checked
 * first, before the scratch use clobbers them. */
#define SOAK_FILL(imm, num) \
    movz    x##num, imm ;

#define SOAK_CHECK(imm, num) \
    cmp     x##num, imm ; \
    b.eq    9f ; \
    mov     x10, x##num ; \
    movz    x9, imm ; \
    b       soak_bad ; \
9:  ;

#define FOR_X_SOAK_FILL(M) M(#2, 2)  M(#3, 3)  M(#4, 4)  M(#5, 5) \
                     M(#6, 6)  M(#7, 7)  M(#8, 8)  M(#9, 9)  \
                     M(#10, 10) M(#11, 11) M(#12, 12) M(#13, 13) \
                     M(#14, 14) M(#15, 15) M(#16, 16) M(#17, 17) \
                     M(#18, 18) M(#19, 19) \
                     M(#23, 23) M(#24, 24) M(#25, 25) M(#26, 26) \
                     M(#27, 27) M(#28, 28) M(#29, 29) M(#30, 30)

#define FOR_X_SOAK_CHECK(M) M(#4, 4)  M(#5, 5)  M(#6, 6)  M(#7, 7)  \
                     M(#8, 8)  M(#9, 9)  M(#10, 10) M(#11, 11) \
                     M(#12, 12) M(#13, 13) M(#14, 14) M(#15, 15) \
                     M(#16, 16) M(#17, 17) M(#18, 18) M(#19, 19) \
                     M(#23, 23) M(#24, 24) M(#25, 25) M(#26, 26) \
                     M(#27, 27) M(#28, 28) M(#29, 29) M(#30, 30)

.global vm_guest_soak_start
vm_guest_soak_start:
    b       guest_main

/* Main: no interrupts, no stack (the helpers are leaves). */
.balign 128
guest_main:
    movz    x20, #0x0900, lsl #16   /* PL011 */
    adr     x1, msg_fill
    bl      puts

    movz    x22, #0x4000, lsl #16
    add     x22, x22, #0xF00        /* the round counter in guest RAM;
                                     * x22 keeps the pointer the whole
                                     * run, so the fill must not take it */
    movz    x21, #0
    str     x21, [x22]

round:
    ldr     x21, [x22]              /* r = 1..SOAK_ROUNDS */
    FOR_X_SOAK_FILL(SOAK_FILL)
    movz    x0, #0x4020, lsl #16
    mov     sp, x0                  /* parked at the top of guest RAM */
    mov     x0, x21                 /* the round, in a register */
    add     x1, x21, #0x100         /* ...and a second copy of it */
    movz    x20, #0xD00D, lsl #16
    add     x20, x20, #0x2000       /* the soak doorbell - silent host */
doorbell_here:
    str     xzr, [x20]

    /* Verify this round; the counter in RAM is the reference for the
     * round values. x2/x3 are checked first: they become the verify's
     * own scratch right after (the first build checked them last, once
     * they had carried scratch - the guaranteed MISMATCH x2 CI caught
     * before the guest got past round one). */
    SOAK_CHECK(#2, 2)
    SOAK_CHECK(#3, 3)
    ldr     x3, [x22]
    cmp     x0, x3
    b.eq    1f
    mov     x10, x0
    movz    x9, #0
    b       soak_bad
1:  add     x3, x3, #0x100
    cmp     x1, x3
    b.eq    2f
    mov     x10, x1
    movz    x9, #1
    b       soak_bad
2:  cmp     x21, x0
    b.eq    3f
    mov     x10, x21
    movz    x9, #21
    b       soak_bad
3:  FOR_X_SOAK_CHECK(SOAK_CHECK)
    movz    x2, #0x4020, lsl #16
    cmp     sp, x2
    b.eq    4f
    mov     x10, sp
    movz    x9, #99                 /* 99 names the sp in the report */
    b       soak_bad
4:  ldr     x3, [x22]
    add     x3, x3, #1
    str     x3, [x22]
    movz    x2, #SOAK_ROUNDS
    cmp     x3, x2
    b.ls    round                   /* another 100th of the soak */

    movz    x20, #0x0900, lsl #16   /* the PL011, for the report */
    adr     x1, msg_ok
    bl      puts

    movz    x0, #0x8400, lsl #16
    movk    x0, #0x0008             /* PSCI SYSTEM_OFF */
    hvc     #0
5:  wfi
    b       5b                      /* not reached */

/* x9 = register number, x10 = actual value. Only reachable during the
 * verify, so the calls here can clobber anything. */
soak_bad:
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
6:  wfi
    b       6b                      /* the smoke's check_not MISMATCH sees it */

/* x1 = NUL-terminated string -> PL011 DR (x20). Clobbers x1, w3. */
puts:
    ldrb    w3, [x1], #1
    cbz     w3, 1f
    strb    w3, [x20]
    b       puts
1:  ret

/* x1 = 64-bit value -> 16 uppercase hex digits on the PL011. Clobbers
 * x1, x2, w3. */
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
    .asciz  "  Soak guest: 100 doorbell round trips, verified each time\r\n"
msg_ok:
    .asciz  "  Soak: 100/100 doorbell round trips intact\r\n"
msg_bad_reg:
    .asciz  "  MISMATCH x"
msg_bad_got:
    .asciz  " got 0x"
msg_crlf:
    .asciz  "\r\n"
    .balign 4
.global vm_guest_soak_end
vm_guest_soak_end:
