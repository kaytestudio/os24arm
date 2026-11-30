/**
 * @file vm_cmd.c
 * @brief VM shell command: the hypervisor's "userspace" (see hyp.h)
 *
 * Plays the part QEMU plays for KVM: sets up the VM, attaches device
 * models (here just the PL011), and loops on vcpu_run(), handling each
 * exit and pumping host console input into the guest's UART between
 * runs. Ctrl-] typed on the console stops the guest and returns to the
 * shell, the same escape as telnet.
 */

#include "hyp.h"
#include "gicv3.h"
#include "vm_pl011.h"
#include "string.h"
#include "uart.h"
#include "kprintf.h"

/* Built-in test guest (vm_guest_hello.S) */
extern const uint8_t vm_guest_hello_start[];
extern const uint8_t vm_guest_hello_end[];

/* Built-in fault-attribution guest (vm_guest_fault.S) */
extern const uint8_t vm_guest_fault_start[];
extern const uint8_t vm_guest_fault_end[];

/* Built-in ISV-less (SIMD) fault guest (vm_guest_fp_fault.S) */
extern const uint8_t vm_guest_fp_fault_start[];
extern const uint8_t vm_guest_fp_fault_end[];

/* Built-in vector-integrity guest (vm_guest_vec.S) */
extern const uint8_t vm_guest_vec_start[];
extern const uint8_t vm_guest_vec_end[];

/* Built-in register-integrity guest (vm_guest_regs.S) */
extern const uint8_t vm_guest_regs_start[];
extern const uint8_t vm_guest_regs_end[];

/* Built-in system-register-integrity guest (vm_guest_sys.S) */
extern const uint8_t vm_guest_sys_start[];
extern const uint8_t vm_guest_sys_end[];

/* Built-in soak guest (vm_guest_soak.S) */
extern const uint8_t vm_guest_soak_start[];
extern const uint8_t vm_guest_soak_end[];

/* Built-in preemption-soak guest (vm_guest_preempt.S) */
extern const uint8_t vm_guest_preempt_start[];
extern const uint8_t vm_guest_preempt_end[];

#define TEST_RAM_IPA   0x40000000UL
#define TEST_RAM_SIZE  (2UL * 1024 * 1024)
#define GUEST_UART     0x09000000UL   /* same spot as on the virt board */
#define ESCAPE_CHAR    0x1D           /* Ctrl-] */

/* The regs guest's doorbell (vm_guest_regs.S): an IPA no device
 * claims. vm_loop answers it by dumping the saved context instead of
 * stopping the guest - the next vcpu_run() completes the exit
 * (complete_mmio steps the PC) and the guest resumes verifying. */
#define REGS_DOORBELL_IPA 0xD00D0000UL
#define SYS_DOORBELL_IPA  0xD00D1000UL
#define SOAK_DOORBELL_IPA 0xD00D2000UL

static struct vm test_vm;
static struct vm_pl011 test_uart;

static void put_hex64(uint64_t v)
{
    static const char hex[] = "0123456789ABCDEF";
    uart_puts("0x");
    for (int shift = 60; shift >= 0; shift -= 4)
        uart_putc(hex[(v >> shift) & 0xF]);
}

static void vm_report_error(struct vm *vm)
{
    uart_puts("\r\n[VM] guest stopped: unhandled trap, ESR_EL2=");
    put_hex64(vm->vcpu.run.esr);
    kprintf(" (EC 0x%x) at guest PC ", (unsigned)(vm->vcpu.run.esr >> 26));
    put_hex64(vm->vcpu.hv.guest.pc);
    uart_puts("\r\n");
}

/* Host console -> guest UART. Returns 1 if the escape key was typed. */
static int pump_console(struct vm_pl011 *uart)
{
    while (uart_ready()) {
        char c = uart_getc();
        if (c == ESCAPE_CHAR)
            return 1;
        vm_pl011_receive(uart, (uint8_t)c);   /* full FIFO: dropped, like an overrun */
    }
    return 0;
}

struct vm_stats {
    uint32_t mmio, intr, idle;
};

/* The saved context at the doorbell exit: x0..x30 as the guest left
 * them, the SP_EL1 the switch carries, and the PC of the doorbell store
 * itself - complete_mmio hasn't stepped it yet. The smoke pairs the pc
 * line with the guest's own announcement of the same address. */
static void vm_dump_gprs(struct vm *vm)
{
    struct hyp_ctx *g = &vm->vcpu.hv.guest;

    uart_puts("[VM] guest registers at the doorbell exit:\r\n");
    for (unsigned i = 0; i <= 30; i++) {
        uart_puts("  x");
        kprintf("%u = ", i);
        put_hex64(g->x[i]);
        uart_puts("\r\n");
    }
    uart_puts("  sp = ");
    put_hex64(g->sys[CTX_SYS_SP_EL1]);
    uart_puts("\r\n  pc = ");
    put_hex64(g->pc);
    uart_puts("\r\n");
}

/* The saved EL1 system-register bank at the sys doorbell exit: the
 * twelve registers the sys guest fills (AMAIR/AFSR0/AFSR1 are absent:
 * implementation-defined, QEMU's TCG doesn't retain their writes), in
 * its index order, plus the PC of the doorbell store itself -
 * complete_mmio hasn't stepped it yet. The smoke pairs that pc with
 * the guest's own announcement of the same address. */
static void vm_dump_sysregs(struct vm *vm)
{
    struct hyp_ctx *g = &vm->vcpu.hv.guest;

    uart_puts("[VM] guest system registers at the doorbell exit:\r\n");
    uart_puts("  tpidr_el1 = ");
    put_hex64(g->sys[CTX_SYS_TPIDR_EL1]);
    uart_puts("\r\n  tpidr_el0 = ");
    put_hex64(g->sys[CTX_SYS_TPIDR_EL0]);
    uart_puts("\r\n  tpidrro_el0 = ");
    put_hex64(g->sys[CTX_SYS_TPIDRRO_EL0]);
    uart_puts("\r\n  cntkctl_el1 = ");
    put_hex64(g->sys[CTX_SYS_CNTKCTL]);
    uart_puts("\r\n  par_el1 = ");
    put_hex64(g->sys[CTX_SYS_PAR]);
    uart_puts("\r\n  mdscr_el1 = ");
    put_hex64(g->sys[CTX_SYS_MDSCR]);
    uart_puts("\r\n  sp_el0 = ");
    put_hex64(g->sys[CTX_SYS_SP_EL0]);
    uart_puts("\r\n  elr_el1 = ");
    put_hex64(g->sys[CTX_SYS_ELR]);
    uart_puts("\r\n  far_el1 = ");
    put_hex64(g->sys[CTX_SYS_FAR]);
    uart_puts("\r\n  contextidr_el1 = ");
    put_hex64(g->sys[CTX_SYS_CONTEXTIDR]);
    uart_puts("\r\n  spsr_el1 = ");
    put_hex64(g->sys[CTX_SYS_SPSR]);
    uart_puts("\r\n  esr_el1 = ");
    put_hex64(g->sys[CTX_SYS_ESR]);
    uart_puts("\r\n  doorbell pc = ");
    put_hex64(g->pc);
    uart_puts("\r\n");
}

static void vm_loop(struct vm *vm, struct vm_pl011 *uart)
{
    struct vm_stats st = {0};
    for (;;) {
        if (pump_console(uart)) {
            uart_puts("\r\n[VM] stopped by Ctrl-]\r\n");
            break;
        }
        vcpu_run(&vm->vcpu);
        struct vm_run *run = &vm->vcpu.run;
        switch (run->reason) {
        case VM_EXIT_MMIO:
            st.mmio++;
            if (run->mmio.phys_addr == REGS_DOORBELL_IPA && run->mmio.is_write) {
                vm_dump_gprs(vm);
                continue;
            }
            if (run->mmio.phys_addr == SYS_DOORBELL_IPA && run->mmio.is_write) {
                vm_dump_sysregs(vm);
                continue;
            }
            if (run->mmio.phys_addr == SOAK_DOORBELL_IPA && run->mmio.is_write)
                continue;   /* the soak guest: silent doorbell, it verifies
                             * each round itself - 100 dumps would flood */
            if (vm_pl011_mmio(uart, run) == 0)
                continue;
            uart_puts("\r\n[VM] guest stopped: access to unmapped address ");
            put_hex64(run->mmio.phys_addr);
            uart_puts(" at guest PC ");
            put_hex64(vm->vcpu.hv.guest.pc);
            uart_puts("\r\n");
            goto out;
        case VM_EXIT_INTR:
            st.intr++;
            continue;
        case VM_EXIT_IDLE:
            st.idle++;
            continue;
        case VM_EXIT_SHUTDOWN:
            uart_puts("[VM] guest powered off via PSCI\r\n");
            goto out;
        case VM_EXIT_HALT:
            uart_puts("\r\n[VM] guest halted (WFI with no interrupt source armed)\r\n");
            goto out;
        case VM_EXIT_INTERNAL_ERROR:
            vm_report_error(vm);
            goto out;
        }
    }
out:
    kprintf("[VM] exits: %u MMIO (UART), %u host IRQ, %u WFI idle\r\n",
            st.mmio, st.intr, st.idle);
}

static void cmd_vm_test(void)
{
    struct vm *vm = &test_vm;
    size_t len = (size_t)(vm_guest_hello_end - vm_guest_hello_start);

    if (vm_create(vm, TEST_RAM_IPA, TEST_RAM_SIZE) != 0 ||
        vm_load(vm, TEST_RAM_IPA, vm_guest_hello_start, len) != 0) {
        uart_puts("[VM] could not set up the test guest\r\n");
        return;
    }
    vm_set_entry(vm, TEST_RAM_IPA);
    vm_pl011_init(&test_uart, vm, GUEST_UART, VGIC_IRQ_UART);

    uart_puts("[VM] test guest: 2MB RAM at IPA ");
    put_hex64(TEST_RAM_IPA);
    uart_puts(" (host PA ");
    put_hex64(vm->ram_pa);
    uart_puts(")\r\n");
    kprintf("[VM] devices: PL011 @ 0x%x (SPI %u), GICv2 @ 0x%x/0x%x, virtual timer (PPI %u)\r\n",
            (unsigned)GUEST_UART, VGIC_IRQ_UART - 32,
            (unsigned)VGIC_GICD_BASE, (unsigned)VGIC_GICC_BASE, VGIC_IRQ_VTIMER - 16);
    uart_puts("[VM] Ctrl-] stops the guest\r\n");

    vm_loop(vm, &test_uart);
}

/* The fault-attribution guests: they announce the address of the
 * instruction that will fault before executing it, and the host's
 * stop line names the same PC. The smoke compares the two lines, so
 * attribution is checked, not trusted. The plain store exercises the
 * decoded-syndrome path (MMIO exit, IPA from HPFAR/FAR); FP selects
 * the SIMD store, which has no syndrome decode (ISV = 0) and must
 * come back as an internal error naming the ESR and PC - reachable
 * since the world switch saves/restores the vector registers. */
static void cmd_vm_fault(int fp)
{
    struct vm *vm = &test_vm;
    const uint8_t *start = fp ? vm_guest_fp_fault_start : vm_guest_fault_start;
    const uint8_t *end = fp ? vm_guest_fp_fault_end : vm_guest_fault_end;
    size_t len = (size_t)(end - start);

    if (vm_create(vm, TEST_RAM_IPA, TEST_RAM_SIZE) != 0 ||
        vm_load(vm, TEST_RAM_IPA, start, len) != 0) {
        uart_puts("[VM] could not set up the fault guest\r\n");
        return;
    }
    vm_set_entry(vm, TEST_RAM_IPA);
    vm_pl011_init(&test_uart, vm, GUEST_UART, VGIC_IRQ_UART);

    if (fp)
        uart_puts("[VM] fp fault guest: a SIMD store to unmapped IPA; no syndrome decode, so the hypervisor must refuse it\r\n");
    else
        uart_puts("[VM] fault guest: a store to unmapped IPA; the stop line must name its address and PC\r\n");
    vm_loop(vm, &test_uart);
}

/* The vector-integrity guest: fills all 32 vector registers plus
 * FPCR/FPSR with a recognizable pattern, runs through host preemption
 * ticks (each one a full world switch out and back) and verifies every
 * value - the switch's save/restore is checked for content, not just
 * for the mechanism. */
static void cmd_vm_vec(void)
{
    struct vm *vm = &test_vm;
    size_t len = (size_t)(vm_guest_vec_end - vm_guest_vec_start);

    if (vm_create(vm, TEST_RAM_IPA, TEST_RAM_SIZE) != 0 ||
        vm_load(vm, TEST_RAM_IPA, vm_guest_vec_start, len) != 0) {
        uart_puts("[VM] could not set up the vector guest\r\n");
        return;
    }
    vm_set_entry(vm, TEST_RAM_IPA);
    vm_pl011_init(&test_uart, vm, GUEST_UART, VGIC_IRQ_UART);

    uart_puts("[VM] vector guest: fill, preempt, verify - the switch must carry the state\r\n");
    vm_loop(vm, &test_uart);
    /* Unique to this guest: the smoke waits on it before typing the
     * next command, which must reach the shell and not a guest that
     * never reads its UART. Also proof the exit path ran with a fully
     * dirty FP context. */
    uart_puts("[VM] vector guest done\r\n");
}

static void cmd_vm_regs(void)
{
    struct vm *vm = &test_vm;
    size_t len = (size_t)(vm_guest_regs_end - vm_guest_regs_start);

    if (vm_create(vm, TEST_RAM_IPA, TEST_RAM_SIZE) != 0 ||
        vm_load(vm, TEST_RAM_IPA, vm_guest_regs_start, len) != 0) {
        uart_puts("[VM] could not set up the regs guest\r\n");
        return;
    }
    vm_set_entry(vm, TEST_RAM_IPA);
    vm_pl011_init(&test_uart, vm, GUEST_UART, VGIC_IRQ_UART);

    uart_puts("[VM] regs guest: fill, doorbell, verify - the switch must carry the GPRs too\r\n");
    vm_loop(vm, &test_uart);
    /* Unique to this guest (like cmd_vm_vec's marker): the smoke
     * waits on it before typing the next command. */
    uart_puts("[VM] regs guest done\r\n");
}

static void cmd_vm_sys(void)
{
    struct vm *vm = &test_vm;
    size_t len = (size_t)(vm_guest_sys_end - vm_guest_sys_start);

    if (vm_create(vm, TEST_RAM_IPA, TEST_RAM_SIZE) != 0 ||
        vm_load(vm, TEST_RAM_IPA, vm_guest_sys_start, len) != 0) {
        uart_puts("[VM] could not set up the sysregs guest\r\n");
        return;
    }
    vm_set_entry(vm, TEST_RAM_IPA);
    vm_pl011_init(&test_uart, vm, GUEST_UART, VGIC_IRQ_UART);

    uart_puts("[VM] sysregs guest: fill, doorbell, verify - the switch must carry the system registers too\r\n");
    vm_loop(vm, &test_uart);
    /* Unique to this guest (like the other guests' markers): the smoke
     * waits on it before typing the next command. */
    uart_puts("[VM] sys guest done\r\n");
}

static void cmd_vm_soak(void)
{
    struct vm *vm = &test_vm;
    size_t len = (size_t)(vm_guest_soak_end - vm_guest_soak_start);

    if (vm_create(vm, TEST_RAM_IPA, TEST_RAM_SIZE) != 0 ||
        vm_load(vm, TEST_RAM_IPA, vm_guest_soak_start, len) != 0) {
        uart_puts("[VM] could not set up the soak guest\r\n");
        return;
    }
    vm_set_entry(vm, TEST_RAM_IPA);
    vm_pl011_init(&test_uart, vm, GUEST_UART, VGIC_IRQ_UART);

    uart_puts("[VM] soak guest: 100 doorbell round trips - the switch must not degrade\r\n");
    vm_loop(vm, &test_uart);
    /* Unique to this guest (like the other guests' markers): the smoke
     * waits on it before typing the next command. */
    uart_puts("[VM] soak guest done\r\n");
}

static void cmd_vm_preempt(void)
{
    struct vm *vm = &test_vm;
    size_t len = (size_t)(vm_guest_preempt_end - vm_guest_preempt_start);

    if (vm_create(vm, TEST_RAM_IPA, TEST_RAM_SIZE) != 0 ||
        vm_load(vm, TEST_RAM_IPA, vm_guest_preempt_start, len) != 0) {
        uart_puts("[VM] could not set up the preempt guest\r\n");
        return;
    }
    vm_set_entry(vm, TEST_RAM_IPA);
    vm_pl011_init(&test_uart, vm, GUEST_UART, VGIC_IRQ_UART);

    uart_puts("[VM] preempt soak: 40 vtimer ticks through the preemption path\r\n");
    vm_loop(vm, &test_uart);
    /* Unique to this guest (like the other guests' markers): the smoke
     * waits on it before typing the next command. */
    uart_puts("[VM] preempt guest done\r\n");
}

void vm_print_status(void)
{
    uart_puts("Hypervisor: ");
    if (hyp_available()) {
        kprintf("ready (EL2, stage-2 translation, %u-bit PA)\r\n", (unsigned)hyp_pa_range_bits());
        kprintf("  Preemption: %s\r\n", gicv3_available()
                ? "yes (EL2 timer time slice via host GICv3)"
                : "no (no GICv3 - guests run until they trap)");
        kprintf("  Counter:    %u Hz\r\n", (unsigned)vm_counter_freq());
    } else if (hyp_boot_el != 2) {
        uart_puts("unavailable - kernel was entered at EL1.\r\n");
        uart_puts("  Start QEMU with -machine virt,virtualization=on (scripts/run-vm.sh).\r\n");
    } else {
        uart_puts("unavailable - EL2 bring-up failed (see boot log)\r\n");
    }
}

/* argv[1] arrives upper-cased (main.c) */
void cmd_vm(int argc, char **argv)
{
    uart_puts("\r\n");
    if (argc < 2 || strcmp(argv[1], "STATUS") == 0) {
        vm_print_status();
    } else if (strcmp(argv[1], "TEST") == 0) {
        if (!hyp_available()) {
            vm_print_status();
            return;
        }
        cmd_vm_test();
    } else if (strcmp(argv[1], "FAULT") == 0) {
        if (!hyp_available()) {
            vm_print_status();
            return;
        }
        cmd_vm_fault(argc > 2 && strcmp(argv[2], "FP") == 0);
    } else if (strcmp(argv[1], "VEC") == 0) {
        if (!hyp_available()) {
            vm_print_status();
            return;
        }
        cmd_vm_vec();
    } else if (strcmp(argv[1], "REGS") == 0) {
        if (!hyp_available()) {
            vm_print_status();
            return;
        }
        cmd_vm_regs();
    } else if (strcmp(argv[1], "SYS") == 0) {
        if (!hyp_available()) {
            vm_print_status();
            return;
        }
        cmd_vm_sys();
    } else if (strcmp(argv[1], "SOAK") == 0) {
        if (!hyp_available()) {
            vm_print_status();
            return;
        }
        cmd_vm_soak();
    } else if (strcmp(argv[1], "PREEMPT") == 0) {
        if (!hyp_available()) {
            vm_print_status();
            return;
        }
        cmd_vm_preempt();
    } else {
        uart_puts("Usage: VM [STATUS]  - show hypervisor state\r\n");
        uart_puts("       VM TEST      - boot the built-in test guest (Ctrl-] stops it)\r\n");
        uart_puts("       VM FAULT     - boot a guest that touches unmapped memory\r\n");
        uart_puts("       VM FAULT FP  - the same, with a SIMD store (no syndrome decode)\r\n");
        uart_puts("       VM VEC       - verify the vector state survives preemption\r\n");
        uart_puts("       VM REGS      - verify the GPR state survives the switch\r\n");
        uart_puts("       VM SYS       - verify the EL1 system registers survive the switch\r\n");
        uart_puts("       VM SOAK      - 100 doorbell round trips, verified each time\r\n");
        uart_puts("       VM PREEMPT   - soak the preemption path (40 ticks, verified)\r\n");
    }
}
