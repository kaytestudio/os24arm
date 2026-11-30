/**
 * @file vm_guest_preempt.S
 * @brief Built-in preemption-soak guest for `VM PREEMPT` (kernel/src/vm_cmd.c)
 *
 * VM SOAK cycles the MMIO-exit path 100 times; this one soaks the other
 * exit the host sees in volume: the preemption path. The guest fills
 * the regs pattern, arms its virtual timer at 10 ms and spins with
 * interrupts unmasked - no doorbell: every exit is the host's slice
 * expiring (HYP_EXIT_IRQ / VM_EXIT_INTR) plus the vGIC picking up the
 * guest's timer line, forty times. The silent IRQ handler counts ticks
 * in guest RAM (x21 mirrors it) and reloads the deadline; at 40 the
 * guest stops the timer and verifies everything: the pattern registers
 * (the handler must have preserved them across 40 runs), the counter
 * register and its RAM copy, and sp. A mismatch names the register;
 * 97/98/99 name the counter copy, the RAM counter, the sp.
 *
 * Workers, outside the pattern like the soak guest's x20/x22: x9
 * (the GICD pointer during init - the first CI run caught the fill's
 * x9 = 9 being overwritten by the GIC init, and the verify comparing
 * against 9 mismatching guaranteed), x20 UART, x21 counter copy, x22
 * counter pointer, x23 GICC, x24 timer reload - the init and the
 * handler may clobber those freely. The verify's scratch is x0/x1,
 * also outside the pattern, so there is no ordering hazard (VM SOAK's
 * first build checked its scratch registers last).
 *
 * Same conventions as the timer guests: copied into guest RAM at a
 * 2MB-aligned IPA, position-independent (adr for code), guest EL1 with
 * the MMU off, leaf helpers (no stack outside the handler's 16-byte
 * stash). No FP use - CPACR stays alone; this guest is about the GPR
 * pattern and the tick path.
 */

#define IRQ_VTIMER 27
#define TICKS      40
#define GICC_IAR   0x00C
#define GICC_EOIR  0x010

.section ".rodata.vm_guest", "a"
.balign 2048

.global vm_guest_preempt_start
vm_guest_preempt_start:
    b       guest_main

/* xN = N. The immediates arrive pre-prefixed: a bare #N in the macro
 * would be cpp's stringize (VM VEC hit that first). */
#define PRE_FILL(imm, num) \
    movz    x##num, imm ;

#define PRE_CHECK(imm, num) \
    cmp     x##num, imm ; \
    b.eq    9f ; \
    mov     x10, x##num ; \
    movz    x9, imm ; \
    b       preempt_bad ; \
9:  ;

/* The pattern: x2..x8, x10..x19 and x25..x30. x0/x1 are the verify's
 * scratch, x9/x20..x24 the init's and the handler's workers. */
#define FOR_X_PREEMPT(M) M(#2, 2)  M(#3, 3)  M(#4, 4)  M(#5, 5)  M(#6, 6) \
                     M(#7, 7)  M(#8, 8)  M(#10, 10) \
                     M(#11, 11) M(#12, 12) M(#13, 13) M(#14, 14) \
                     M(#15, 15) M(#16, 16) M(#17, 17) M(#18, 18) \
                     M(#19, 19) \
                     M(#25, 25) M(#26, 26) M(#27, 27) M(#28, 28) \
                     M(#29, 29) M(#30, 30)

/* Vector table: only IRQ from the current EL (SPx) is expected. */
.balign 2048
guest_vectors:
    .rept 5
    .balign 128
    b       .
    .endr
    .balign 128
    b       guest_irq               /* +0x280: IRQ, current EL, SPx */
    .rept 10
    .balign 128
    b       .
    .endr

/* Main */
.balign 128
guest_main:
    movz    x20, #0x0900, lsl #16   /* PL011 */
    movz    x23, #0x0801, lsl #16   /* GICC */
    adr     x0, vm_guest_preempt_start
    add     x0, x0, #0x200, lsl #12 /* stack at the top of 2MB of RAM */
    mov     sp, x0
    adr     x0, guest_vectors
    msr     vbar_el1, x0
    isb

    movz    x22, #0x4000, lsl #16
    add     x22, x22, #0xF00        /* tick counter in guest RAM */
    movz    x0, #0
    str     x0, [x22]
    mov     x21, x0

    adr     x1, msg_fill
    bl      puts

    FOR_X_PREEMPT(PRE_FILL)

    /* GIC + virtual timer, 100 ms ticks - the VM VEC guest's shape,
     * minus the per-tick UART prints (this guest prints every tick
     * anyway, zero-padded, so a stall is visible in the console). */
    movz    x9, #0x0800, lsl #16    /* GICD */
    mov     w0, #1
    str     w0, [x9]                /* GICD_CTLR */
    mov     w0, #(1 << IRQ_VTIMER)
    str     w0, [x9, #0x100]        /* ISENABLER0 */
    mov     w0, #0xFF
    str     w0, [x23, #4]           /* GICC_PMR */
    mov     w0, #1
    str     w0, [x23]               /* GICC_CTLR */

    mrs     x24, cntfrq_el0
    mov     x0, #10
    udiv    x24, x24, x0            /* 100 ms - the interval every guest
                                     * that ever ticked uses; at 10ms
                                     * (== the host slice) not one tick
                                     * was ever delivered and the guest
                                     * spun silently for the whole wait */
    msr     cntv_tval_el0, x24
    mov     x0, #1                  /* ENABLE, not IMASK */
    msr     cntv_ctl_el0, x0
    msr     daifclr, #2             /* take IRQs */

    /* Spin until 40 ticks - and, because not one tick was ever
     * delivered to this guest while every other guest's ticks work,
     * poll three times early on and print what the guest itself sees:
     * the timer's raw CNTV_CTL and the vGIC's IAR. The delay is a pure
     * counting loop (no counter reads): if these lines appear at all,
     * the guest is executing and cntpct was the earlier stall; if the
     * timer expired but IAR holds 0x1B, the delivery (HCR_VI) is what
     * is broken; a spurious IAR means the guest's own enable state.
     * The poll EOIs a consumed tick back without counting it - only
     * the real handler advances the count. */
1:  cmp     x21, #TICKS
    b.hs    9f
    ldr     x1, [x22, #8]
    cmp     x1, #3
    b.hs    1b                      /* three polls said enough */
    sub     sp, sp, #48
    stp     x0, x1, [sp]
    stp     x2, x3, [sp, #16]
    stp     x29, x30, [sp, #32]
    movz    x0, #10000
2:  movz    x1, #10000
3:  subs    x1, x1, #1
    b.ne    3b
    subs    x0, x0, #1
    b.ne    2b
    adr     x1, msg_poll
    bl      puts
    mrs     x1, cntv_ctl_el0
    bl      put_hex64
    adr     x1, msg_poll_iar
    bl      puts
    ldr     w1, [x23, #GICC_IAR]
    and     x1, x1, #0x3FF
    bl      put_hex64
    adr     x1, msg_crlf
    bl      puts
    cmp     x1, #IRQ_VTIMER
    b.ne    4f
    movz    x1, #IRQ_VTIMER
    str     w1, [x23, #GICC_EOIR]   /* give the polled tick back */
4:  ldr     x1, [x22, #8]
    add     x1, x1, #1
    str     x1, [x22, #8]
    ldp     x29, x30, [sp, #32]
    ldp     x2, x3, [sp, #16]
    ldp     x0, x1, [sp]
    add     sp, sp, #48
    b       1b
9:  msr     cntv_ctl_el0, xzr       /* timer off before the verify */

    /* Verify: counter register and RAM copy first (x0/x1 scratch),
     * then the pattern, then sp. */
    ldr     x0, [x22]
    movz    x1, #TICKS
    cmp     x0, x1
    b.eq    2f
    mov     x10, x0
    movz    x9, #98                 /* 98: the RAM counter */
    b       preempt_bad
2:  cmp     x21, x0
    b.eq    3f
    mov     x10, x21
    movz    x9, #97                 /* 97: the counter copy */
    b       preempt_bad
3:  FOR_X_PREEMPT(PRE_CHECK)
    movz    x0, #0x4020, lsl #16
    cmp     sp, x0
    b.eq    4f
    mov     x10, sp
    movz    x9, #99                 /* 99: the sp */
    b       preempt_bad
4:  movz    x20, #0x0900, lsl #16   /* the PL011 back, for the report */
    adr     x1, msg_ok
    bl      puts

    movz    x0, #0x8400, lsl #16
    movk    x0, #0x0008             /* PSCI SYSTEM_OFF */
    hvc     #0
5:  wfi
    b       5b                      /* not reached */

/* The vtimer tick only: count it in RAM (x21 mirrors), reload, EOI.
 * Milestones at 10/20/40 say the injection path works at all (and
 * nothing at 30: the smoke's "tick 3" check must not match a milestone).
 * The bl'ing saves what it touches - x30 is a pattern register. */
guest_irq:
    sub     sp, sp, #48
    stp     x0, x1, [sp]
    stp     x2, x3, [sp, #16]
    stp     x29, x30, [sp, #32]

    ldr     w0, [x23, #GICC_IAR]
    and     x0, x0, #0x3FF
    cmp     x0, #IRQ_VTIMER
    b.ne    1f
    ldr     x1, [x22]
    add     x1, x1, #1
    str     x1, [x22]
    mov     x21, x1
    /* Every tick, zero-padded: where the count stalls is the failing
     * half of the mechanism. The padding also keeps these lines from
     * matching the smoke's "tick 3"/"tick 6" checks (a bare 30 or 60
     * would). */
    adr     x1, msg_tick
    bl      puts
    mov     x1, x21
    bl      put_dec2p
    adr     x1, msg_crlf
    bl      puts
    msr     cntv_tval_el0, x24      /* next deadline; drops the line now */
1:  str     w0, [x23, #GICC_EOIR]
    ldp     x29, x30, [sp, #32]
    ldp     x2, x3, [sp, #16]
    ldp     x0, x1, [sp]
    add     sp, sp, #48
    eret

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

/* Same, zero-padded to two digits - the tick lines must not contain
 * "tick 3" or "tick 6", which the smoke asserts for the hello guest. */
put_dec2p:
    mov     x3, #10
    udiv    x2, x1, x3              /* tens */
    msub    x1, x2, x3, x1          /* ones */
    add     w3, w2, #'0'
    strb    w3, [x20]
    add     w3, w1, #'0'
    strb    w3, [x20]
    ret

/* x9 = register number, x10 = actual value (97/98/99: counter copy,
 * RAM counter, sp). Only reachable from the verify. */
preempt_bad:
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

msg_fill:
    .asciz  "  Preempt soak guest: spinning through 40 vtimer ticks\r\n"
msg_poll:
    .asciz  "  poll ctl=0x"
msg_poll_iar:
    .asciz  " iar=0x"
msg_tick:
    .asciz  "  preempt tick "
msg_ok:
    .asciz  "  Preempt soak: 40/40 ticks, registers intact\r\n"
msg_bad_reg:
    .asciz  "  MISMATCH x"
msg_bad_got:
    .asciz  " got 0x"
msg_crlf:
    .asciz  "\r\n"
    .balign 4
.global vm_guest_preempt_end
vm_guest_preempt_end:
