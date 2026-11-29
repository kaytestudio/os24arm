/**
 * @file vm_guest_fp_fault.S
 * @brief Built-in guest-FP refusal guest for `VM FAULT FP` (kernel/src/vm_cmd.c)
 *
 * The data-store fault guest (vm_guest_fault.S) covers the decoded
 * path: handle_dabt reads SAS/SRT out of the syndrome and turns the
 * abort into an MMIO exit. This one covers a different refusal: the
 * hypervisor does not switch FP/SIMD vector state (hyp.h:
 * CPTR_EL2_GUEST keeps TFP set), so the guest's FIRST FP instruction
 * traps to EL2 (EC 0x07, FP/SIMD trap) and lands in handle_trap's
 * default branch - exit_internal, with a stop line naming ESR,
 * exception class and PC. The guest announces that instruction's
 * address before executing it, same trick as the data guest, so the
 * smoke can compare the two lines. The store below it is the guest's
 * intent and is never reached.
 */

#define FAULT_IPA_HI 0xDEAD             /* 0x00000000DEAD0000: unmapped */

.section ".rodata.vm_guest", "a"
.balign 2048

.global vm_guest_fp_fault_start
vm_guest_fp_fault_start:
    movz    x20, #0x0900, lsl #16   /* PL011 */

    adr     x1, msg_about
    bl      puts

    adr     x1, msg_at
    bl      puts
    adr     x1, fp_trap_here
    bl      put_hex64
    adr     x1, msg_crlf
    bl      puts

    /* SIMD is trapped at EL1 until CPACR says otherwise; the world
     * switch saves this register, the vectors below it does not. */
    mov     x0, #(3 << 20)          /* CPACR_EL1.FPEN = 0b11 */
    msr     cpacr_el1, x0
    isb

    movz    x0, #FAULT_IPA_HI, lsl #16
    dsb     sy
    /* The first FP instruction is the one the hypervisor refuses
     * (CPTR_EL2.TFP), whatever the store behind it would have faulted
     * on - so this label, not the store, is what we announced. */
fp_trap_here:
    movi    v0.16b, #0
    st1     {v0.16b}, [x0]          /* ISV = 0: not reached, see above */

    adr     x1, msg_nofault
    bl      puts
1:  wfe
    b       1b

/* x1 = NUL-terminated string -> PL011 DR (x20). Clobbers x1, w3. */
puts:
    ldrb    w3, [x1], #1
    cbz     w3, 1f
    strb    w3, [x20]
    b       puts
1:  ret

/* x1 = 64-bit value -> 16 uppercase hex digits on the PL011. */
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

msg_about:
    .asciz  "  FP fault guest: the hypervisor refuses guest FP/SIMD (no vector state switching)\r\n"
msg_at:
    .asciz  "  fp fault will be at PC 0x"
msg_crlf:
    .asciz  "\r\n"
msg_nofault:
    .asciz  "  ERROR: the store was not stopped\r\n"
    .balign 4
.global vm_guest_fp_fault_end
vm_guest_fp_fault_end:
