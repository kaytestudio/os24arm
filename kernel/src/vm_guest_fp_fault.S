/**
 * @file vm_guest_fp_fault.S
 * @brief Built-in ISV-less fault guest for `VM FAULT FP` (kernel/src/vm_cmd.c)
 *
 * The data-store fault guest (vm_guest_fault.S) covers the decoded
 * path: handle_dabt reads SAS/SRT out of the syndrome and turns the
 * abort into an MMIO exit. This one covers the branch next to it - a
 * SIMD store has no syndrome decode (ESR_EL2.ISV = 0), so the
 * hypervisor must refuse it: exit_internal -> VM_EXIT_INTERNAL_ERROR,
 * and vm_report_error names the ESR, the exception class (0x24: a
 * data abort from a lower exception level - the guest's EL1, as seen
 * from EL2) and the guest PC. The guest announces the store's address
 * first, same trick as the data guest, so the smoke can compare the
 * two lines.
 *
 * Reaching that abort needs guest FP/SIMD to work at all: the world
 * switch switches the vector registers (hyp_entry.S save_fp/restore_fp)
 * and CPTR_EL2 no longer traps them - until that, the guest's first FP
 * instruction trapped with EC 0x07 instead, which is what this guest's
 * first CI run caught. The switch saves that CPACR write too.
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
    adr     x1, fault_here
    bl      put_hex64
    adr     x1, msg_crlf
    bl      puts

    /* SIMD is trapped at EL1 until CPACR says otherwise; the world
     * switch saves this register, the vector registers it now also
     * saves. */
    mov     x0, #(3 << 20)          /* CPACR_EL1.FPEN = 0b11 */
    msr     cpacr_el1, x0
    isb

    movz    x0, #FAULT_IPA_HI, lsl #16
    movi    v0.16b, #0
    dsb     sy
fault_here:
    st1     {v0.16b}, [x0]          /* ISV = 0: the hypervisor must refuse */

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

msg_about:
    .asciz  "  FP fault guest: a SIMD store to unmapped IPA (no syndrome decode)\r\n"
msg_at:
    .asciz  "  fp fault will be at PC 0x"
msg_crlf:
    .asciz  "\r\n"
msg_nofault:
    .asciz  "  ERROR: the store was not stopped\r\n"
    .balign 4
.global vm_guest_fp_fault_end
vm_guest_fp_fault_end:
