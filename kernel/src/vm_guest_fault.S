/**
 * @file vm_guest_fault.S
 * @brief Built-in fault-attribution guest for `VM FAULT` (kernel/src/vm_cmd.c)
 *
 * The hello guest (vm_guest_hello.S) exercises the devices the
 * hypervisor models; this one exercises the exit that reports a guest
 * gone wrong. It announces the exact address of a store to unmapped
 * IPA space (adr against the faulting instruction), then does the
 * store: the host must stop it naming that same IPA and PC, and the
 * smoke compares the two lines - so stage-2 abort attribution
 * (HPFAR/FAR to IPA, ELR to PC) is asserted, not assumed. Not reached
 * past the store; if it ever were, it says so loudly instead of
 * passing silently.
 *
 * Same conventions as the hello guest: copied into guest RAM at a
 * 2MB-aligned IPA, position-independent (adr only), runs at guest EL1
 * with the MMU off. No interrupts and no stack: the fault ends the
 * run, and puts/put_hex64 are leaves.
 */

#define FAULT_IPA_HI 0xDEAD             /* 0x00000000DEAD0000: unmapped */

.section ".rodata.vm_guest", "a"
.balign 2048

.global vm_guest_fault_start
vm_guest_fault_start:
    movz    x20, #0x0900, lsl #16   /* PL011 */

    adr     x1, msg_about
    bl      puts

    /* The faulting instruction's address, as loaded: the host's stop
     * line must repeat this exactly. */
    adr     x1, msg_at
    bl      puts
    adr     x1, fault_here
    bl      put_hex64
    adr     x1, msg_crlf
    bl      puts

    movz    x0, #FAULT_IPA_HI, lsl #16
    dsb     sy
fault_here:
    str     xzr, [x0]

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
    .asciz  "  Fault guest: storing to unmapped IPA 0x00000000DEAD0000\r\n"
msg_at:
    .asciz  "  fault will be at PC 0x"
msg_crlf:
    .asciz  "\r\n"
msg_nofault:
    .asciz  "  ERROR: the store was not stopped\r\n"
    .balign 4
.global vm_guest_fault_end
vm_guest_fault_end:
