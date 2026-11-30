/**
 * @file vm_guest_vec.S
 * @brief Built-in vector-integrity guest for `VM VEC` (kernel/src/vm_cmd.c)
 *
 * The world switch saves and restores FP/SIMD state (hyp_entry.S
 * save_fp/restore_fp), but non-trapping proves only the mechanism, not
 * the contents: if a save or restore missed a register, the guest's
 * vector state would be corrupted silently. This guest fills all 32
 * vector registers and the control registers with recognizable values,
 * then runs through host preemption ticks - each one a full world
 * switch out and back - and verifies every value afterwards, twice
 * (spinning ticks, where the host preempts a running guest, and WFI
 * ticks, where it wakes one). A mismatch is named by register: the
 * smoke asserts the pass line and the absence of MISMATCH.
 *
 * The 32 unrolled accesses come from the C preprocessor (.S files go
 * through it): .irp substitution proved uneven under the toolchains
 * this kernel builds with.
 */

#define TICKS_SPIN    3
#define TICKS_TOTAL   6

#define PL011_IMSC      0x38
#define GICD_ISENABLER0 0x100
#define GICC_PMR        0x04
#define GICC_IAR        0x0C
#define GICC_EOIR       0x10
#define IRQ_VTIMER      27

/* vN.d[0] = 0xB000_0000_0000_0000, vN.d[1] = N. The immediates arrive
 * pre-prefixed (#0..#31): a bare #N in the macro would be cpp's
 * stringize, and movz wanted an integer, not "0". */
#define VEC_FILL(imm, num) \
    movz    x0, #0xB000, lsl #48 ; \
    movz    x1, imm ; \
    ins     v##num.d[0], x0 ; \
    ins     v##num.d[1], x1 ;

#define VEC_CHECK(imm, num) \
    movz    x1, imm ; \
    umov    x0, v##num.d[0] ; \
    movz    x2, #0xB000, lsl #48 ; \
    cmp     x0, x2 ; \
    b.ne    vec_mismatch ; \
    umov    x0, v##num.d[1] ; \
    cmp     x0, imm ; \
    b.ne    vec_mismatch ;

#define FOR_V0_31(M) M(#0, 0) M(#1, 1) M(#2, 2) M(#3, 3) M(#4, 4) \
                     M(#5, 5) M(#6, 6) M(#7, 7) M(#8, 8) M(#9, 9) \
                     M(#10, 10) M(#11, 11) M(#12, 12) M(#13, 13) \
                     M(#14, 14) M(#15, 15) M(#16, 16) M(#17, 17) \
                     M(#18, 18) M(#19, 19) M(#20, 20) M(#21, 21) \
                     M(#22, 22) M(#23, 23) M(#24, 24) M(#25, 25) \
                     M(#26, 26) M(#27, 27) M(#28, 28) M(#29, 29) \
                     M(#30, 30) M(#31, 31)

.section ".rodata.vm_guest", "a"
.balign 2048

.global vm_guest_vec_start
vm_guest_vec_start:
    b       guest_main

/* Vector table: only IRQ from the current EL (SPx) is expected */
.balign 2048
guest_vectors:
    .rept 5
    .balign 128
    b       .                       /* sync/IRQ/FIQ/SError from SP0, sync from SPx */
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
    adr     x0, vm_guest_vec_start
    add     x0, x0, #0x200, lsl #12 /* stack at the top of 2MB of RAM */
    mov     sp, x0
    adr     x0, guest_vectors
    msr     vbar_el1, x0
    isb

    /* Guest FP on (the world switch saves this register too). */
    movz    x0, #0x30, lsl #16      /* CPACR_EL1.FPEN = 0b11 (3 << 20) */
    msr     cpacr_el1, x0
    isb

    /* The pattern: nothing a fresh context would hold by accident. */
    movz    x0, #0x100, lsl #16     /* FPCR: RZ rounding (1 << 24) */
    msr     fpcr, x0
    movz    x0, #1                  /* FPSR: IOC (bit 0) */
    msr     fpsr, x0
    FOR_V0_31(VEC_FILL)

    adr     x1, msg_filled
    bl      puts

    /* GIC + virtual timer, 100ms ticks - the hello guest's shape. */
    movz    x9, #0x0800, lsl #16    /* GICD */
    mov     w0, #1
    str     w0, [x9]                /* GICD_CTLR */
    mov     w0, #(1 << IRQ_VTIMER)
    str     w0, [x9, #GICD_ISENABLER0]
    mov     w0, #0xFF
    str     w0, [x23, #GICC_PMR]
    mov     w0, #1
    str     w0, [x23]               /* GICC_CTLR */

    mrs     x24, cntfrq_el0
    mov     x0, #10
    udiv    x24, x24, x0
    mov     x21, #0
    adr     x1, msg_spin
    bl      puts
    msr     cntv_tval_el0, x24
    mov     x0, #1                  /* ENABLE, not IMASK */
    msr     cntv_ctl_el0, x0
    msr     daifclr, #2             /* take IRQs */

2:  cmp     x21, #TICKS_SPIN        /* no trap in here: only preemption ends it */
    b.lo    2b

    bl      vec_verify              /* clobbers x0..x4; prints on mismatch */
    cbnz    x0, vec_poweroff        /* mismatch already announced */
    adr     x1, msg_ok
    bl      puts

    adr     x1, msg_wfi
    bl      puts
3:  wfi
    cmp     x21, #TICKS_TOTAL
    b.lo    3b
    msr     cntv_ctl_el0, xzr       /* timer off */

    bl      vec_verify
    cbnz    x0, vec_poweroff
    adr     x1, msg_ok
    bl      puts

vec_poweroff:
    msr     daifset, #2
    adr     x1, msg_bye
    bl      puts
    movz    x0, #0x8400, lsl #16
    movk    x0, #0x0008             /* PSCI_SYSTEM_OFF */
    hvc     #0
4:  wfi                             /* not reached */
    b       4b

/* Verify every value against the pattern. Returns x0 = 0 intact, 1
 * after announcing the first mismatch ("MISMATCH v<N> got 0x..." or
 * "MISMATCH FPCR/FPSR got 0x..."). Clobbers x0..x4. */
vec_verify:
    FOR_V0_31(VEC_CHECK)
    mrs     x0, fpcr
    movz    x2, #0x100, lsl #16
    cmp     x0, x2
    b.ne    vec_mismatch_fpcr
    mrs     x0, fpsr
    movz    x2, #1
    cmp     x0, x2
    b.ne    vec_mismatch_fpsr
    mov     x0, #0
    ret

/* x1 = register number, x0 = actual value */
vec_mismatch:
    sub     sp, sp, #32
    stp     x0, x1, [sp]
    adr     x1, msg_bad_reg
    bl      puts                    /* "  MISMATCH v" */
    ldr     x1, [sp]
    mov     x3, #10
    udiv    x0, x1, x3              /* tens digit */
    msub    x1, x0, x3, x1          /* ones */
    cbz     x0, 1f
    add     w3, w0, #'0'
    strb    w3, [x20]
1:  add     w3, w1, #'0'
    strb    w3, [x20]
    adr     x1, msg_bad_got
    bl      puts                    /* " got 0x" */
    ldr     x1, [sp]
    bl      put_hex64
    adr     x1, msg_crlf
    bl      puts
    add     sp, sp, #32
    mov     x0, #1
    ret

vec_mismatch_fpcr:
    adr     x1, msg_bad_fpcr
    bl      puts                    /* "  MISMATCH FPCR got 0x" */
    mrs     x1, fpcr
    bl      put_hex64
    adr     x1, msg_crlf
    bl      puts
    mov     x0, #1
    ret

vec_mismatch_fpsr:
    adr     x1, msg_bad_fpsr
    bl      puts                    /* "  MISMATCH FPSR got 0x" */
    mrs     x1, fpsr
    bl      put_hex64
    adr     x1, msg_crlf
    bl      puts
    mov     x0, #1
    ret

/* IRQ handler: the vtimer tick only (no UART in this guest). */
guest_irq:
    sub     sp, sp, #48
    stp     x0, x1, [sp]
    stp     x2, x3, [sp, #16]
    stp     x29, x30, [sp, #32]

    ldr     w2, [x23, #GICC_IAR]
    and     w0, w2, #0x3FF
    cmp     w0, #IRQ_VTIMER
    b.ne    irq_done

    add     x21, x21, #1
    adr     x1, msg_tick
    bl      puts
    add     w3, w21, #'0'
    strb    w3, [x20]
    adr     x1, msg_crlf
    bl      puts
    msr     cntv_tval_el0, x24      /* next deadline; drops the line now */

irq_done:
    str     w2, [x23, #GICC_EOIR]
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

msg_filled:
    .asciz  "  Vector integrity: v0..v31, FPCR (RZ), FPSR (IOC) filled\r\n"
msg_spin:
    .asciz  "  Timer: 100ms ticks while spinning (needs host preemption)...\r\n"
msg_ok:
    .asciz  "  Vector check: 32/32 registers, FPCR, FPSR intact\r\n"
msg_wfi:
    .asciz  "  Timer: ticks while sleeping in WFI...\r\n"
msg_tick:
    .asciz  "    tick "
msg_crlf:
    .asciz  "\r\n"
msg_bad_reg:
    .asciz  "  MISMATCH v"
msg_bad_got:
    .asciz  " got 0x"
msg_bad_fpcr:
    .asciz  "  MISMATCH FPCR got 0x"
msg_bad_fpsr:
    .asciz  "  MISMATCH FPSR got 0x"
msg_bye:
    .asciz  "\r\n  Powering off.\r\n"
    .balign 4
.global vm_guest_vec_end
vm_guest_vec_end:
