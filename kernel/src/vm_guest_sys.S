/**
 * @file vm_guest_sys.S
 * @brief Built-in system-register-integrity guest for `VM SYS` (kernel/src/vm_cmd.c)
 *
 * VM REGS checks what the switch carries for the GPRs, VM VEC for the
 * vector state; this one does the EL1 system-register bank
 * (save_sysregs/restore_sysregs switch it on every entry/exit, and
 * nothing asserts what arrives). Fifteen writable-but-inert registers
 * get a tagged value - top half 0x5359 ("SY"), low half the register's
 * index - then a doorbell store to an IPA no device claims (its own,
 * distinct from the regs guest's): the host dumps the saved bank
 * instead of stopping the guest, steps the PC, and the guest verifies
 * every value after resuming.
 *
 * Register choices: TPIDR_EL1/EL0/TPIDRRO_EL0, CNTKCTL_EL1, AMAIR_EL1,
 * PAR_EL1, MDSCR_EL1, SP_EL0, ELR_EL1, FAR_EL1, CONTEXTIDR_EL1,
 * AFSR0/AFSR1_EL1, SPSR_EL1 (a real EL1h|DAIF-masked value, 0x3C5 -
 * data only, no eret consumes it), ESR_EL1. Deliberately absent:
 * CSSELR_EL1 (RES0 bits are masked on write, so the stored value is
 * implementation-defined and cannot be content-checked portably), and
 * the functional set - SCTLR/TTBR/TCR/MAIR/VBAR - which this guest
 * needs or whose contents gate the MMU.
 *
 * Index -> register (the host dump names them in the same order):
 * 1 tpidr_el1   2 tpidr_el0   3 tpidrro_el0  4 cntkctl_el1  5 amair_el1
 * 6 par_el1     7 mdscr_el1   8 sp_el0       9 elr_el1     10 far_el1
 * 11 contextidr_el1           12 afsr0_el1  13 afsr1_el1   14 spsr_el1
 * 15 esr_el1
 *
 * Unlike the regs guest, the helpers may clobber GPRs freely: the GPR
 * half is VM REGS's job, so bl is allowed outside the verify macros
 * (which scratch only x1/x2). Same conventions otherwise: copied into
 * guest RAM at a 2MB-aligned IPA, position-independent (adr only),
 * guest EL1 with the MMU off, no interrupts, leaf helpers (no stack).
 */

.section ".rodata.vm_guest", "a"
.balign 2048

/* Tagged values: 0x5359 ("SY") in the top (32-bit regs: bits 31:16),
 * the index in the low half. movk keeps the first movz's bits. */
#define SYS_FILL64(reg, num) \
    movz    x1, #0x5359, lsl #48 ; \
    movk    x1, num ; \
    msr     reg, x1 ;

#define SYS_FILL32(reg, num) \
    movz    x1, #0x5359, lsl #16 ; \
    movk    x1, num ; \
    msr     reg, x1 ;

/* Read back; on a mismatch name it: x9 = the index, x10 = the actual
 * value. The value moves first so the site also works when the bad
 * register is one the site scratches. */
#define SYS_CHECK64(reg, num) \
    mrs     x1, reg ; \
    movz    x2, #0x5359, lsl #48 ; \
    movk    x2, num ; \
    cmp     x1, x2 ; \
    b.eq    9f ; \
    mov     x10, x1 ; \
    movz    x9, num ; \
    b       sys_bad ; \
9:  ;

#define SYS_CHECK32(reg, num) \
    mrs     x1, reg ; \
    movz    x2, #0x5359, lsl #16 ; \
    movk    x2, num ; \
    cmp     x1, x2 ; \
    b.eq    9f ; \
    mov     x10, x1 ; \
    movz    x9, num ; \
    b       sys_bad ; \
9:  ;

.global vm_guest_sys_start
vm_guest_sys_start:
    b       guest_main

/* Main: no interrupts, no stack (the helpers are leaves). */
.balign 128
guest_main:
    movz    x20, #0x0900, lsl #16   /* PL011 */

    adr     x1, msg_fill
    bl      puts
    adr     x1, msg_at
    bl      puts
    adr     x1, doorbell_here
    bl      put_hex64
    adr     x1, msg_crlf
    bl      puts

    SYS_FILL64(tpidr_el1, #0x1)
    SYS_FILL64(tpidr_el0, #0x2)
    SYS_FILL64(tpidrro_el0, #0x3)
    SYS_FILL64(cntkctl_el1, #0x4)
    SYS_FILL64(amair_el1, #0x5)
    SYS_FILL64(par_el1, #0x6)
    SYS_FILL64(mdscr_el1, #0x7)
    SYS_FILL64(sp_el0, #0x8)
    SYS_FILL64(elr_el1, #0x9)
    SYS_FILL64(far_el1, #0xA)
    SYS_FILL32(contextidr_el1, #0xB)
    SYS_FILL32(afsr0_el1, #0xC)
    SYS_FILL32(afsr1_el1, #0xD)
    movz    x1, #0x3C5              /* SPSR: EL1h, DAIF masked (index 14) */
    msr     spsr_el1, x1
    SYS_FILL32(esr_el1, #0xF)

    movz    x20, #0xD00D, lsl #16
    add     x20, x20, #0x1000       /* the sys doorbell, not the regs one */
doorbell_here:
    str     xzr, [x20]              /* exit: the host dumps, steps, re-enters */

    /* The bank as it came back after a full world switch. */
    SYS_CHECK64(tpidr_el1, #0x1)
    SYS_CHECK64(tpidr_el0, #0x2)
    SYS_CHECK64(tpidrro_el0, #0x3)
    SYS_CHECK64(cntkctl_el1, #0x4)
    SYS_CHECK64(amair_el1, #0x5)
    SYS_CHECK64(par_el1, #0x6)
    SYS_CHECK64(mdscr_el1, #0x7)
    SYS_CHECK64(sp_el0, #0x8)
    SYS_CHECK64(elr_el1, #0x9)
    SYS_CHECK64(far_el1, #0xA)
    SYS_CHECK32(contextidr_el1, #0xB)
    SYS_CHECK32(afsr0_el1, #0xC)
    SYS_CHECK32(afsr1_el1, #0xD)
    mrs     x1, spsr_el1
    movz    x2, #0x3C5
    cmp     x1, x2
    b.eq    1f
    mov     x10, x1
    movz    x9, #0xE
    b       sys_bad
1:  SYS_CHECK32(esr_el1, #0xF)

    movz    x20, #0x0900, lsl #16   /* the PL011 back, for the report */
    adr     x1, msg_ok
    bl      puts

    movz    x0, #0x8400, lsl #16
    movk    x0, #0x0008             /* PSCI SYSTEM_OFF */
    hvc     #0
2:  wfi
    b       2b                      /* not reached */

/* x9 = register index, x10 = actual value. Only reachable after the
 * verify, so the calls here can clobber anything. */
sys_bad:
    movz    x20, #0x0900, lsl #16
    adr     x1, msg_bad_reg
    bl      puts                    /* "  MISMATCH sys" */
    mov     x1, x9
    bl      put_dec2
    adr     x1, msg_bad_got
    bl      puts                    /* " got 0x" */
    mov     x1, x10
    bl      put_hex64
    adr     x1, msg_crlf
    bl      puts
3:  wfi
    b       3b                      /* the smoke's check_not MISMATCH sees it */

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
    .asciz  "  Sysregs guest: 15 EL1 system registers, tag 0x5359 + index\r\n"
msg_at:
    .asciz  "  sys doorbell will be at PC 0x"
msg_ok:
    .asciz  "  Sysreg check: 15/15 registers intact\r\n"
msg_bad_reg:
    .asciz  "  MISMATCH sys"
msg_bad_got:
    .asciz  " got 0x"
msg_crlf:
    .asciz  "\r\n"
    .balign 4
.global vm_guest_sys_end
vm_guest_sys_end:
