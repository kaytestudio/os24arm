# kernel/CMakeLists.txt - Updated with IFS and ext4 support

cmake_minimum_required(VERSION 3.21)

# Kernel source files
if(TARGET_PLATFORM STREQUAL "RPI3")
    # The Pi kernel is the whole prompt plus the storage stack: entry
    # (rpi_boot.S), the serial shell with its own PL011 code (rpi_main.c),
    # the libc layer (string.c), the tiny heap/scheduler/stack-protector
    # modules, the VFS with FAT32 and ext4 (the SD card's boot partition
    # is C:, its ext4 partition \mmc0p2) and the card driver (sdhci.c's
    # generic SDHCI backend on the Arasan EMMC at 0x3F300000 - the
    # controller QEMU's raspi3b attaches -sd to by default; the SDHOST at
    # 0x3F202000 only gets the card if the guest muxes GPIO48-53 to it).
    # The aarch64 list below (GUI, USB, the OS/2 API, the LX loader) has
    # no caller on this board and only bloated kernel8.img.
    set(KERNEL_SOURCES
            src/rpi_boot.S
            src/rpi_main.c
            src/string.c
            src/mem.c
            src/scheduler.c
            src/stack_protector.c
            src/kprintf.c
            src/vfs.c
            src/blkdev.c
            src/mbr.c
            src/gpt.c
            src/fat32.c
            ${CMAKE_SOURCE_DIR}/fs/ext4/ext4.c
            ${CMAKE_SOURCE_DIR}/fs/ext4/ext4_write.c
            src/sdhci.c
    )
    set(LINKER_SCRIPT ${CMAKE_SOURCE_DIR}/rpi_linker.ld)
elseif(TARGET_ARCH STREQUAL "aarch64")
set(KERNEL_SOURCES
        src/mem.c
        src/uart.c
        src/scheduler.c
        src/keyboard.c
        src/vfs.c
        src/blkdev.c
        src/gpt.c
        src/mbr.c               # MBR + extended partitions (OS/2 disks, USB sticks)
        src/fat32.c             # FAT16/FAT32 (the GPT "BOOT" partition)
        src/string.c
        src/kprintf.c
        src/ifs_loader.c        # IFS loader
        src/ai.c                # AI command: command usage and tips
        src/basic.c
        src/kio.c
        src/lx_loader.c         # built-in OS/2 LX (.EXE) loader
        src/stack_protector.c   # -fstack-protector-strong runtime support
        src/unixroot.c          # EMX-style UNIXROOT directory tree (SET UNIXROOT=)
        src/boot_args.c         # boot.S's parked DTB pointer (kernel/include/boot.h)

        src/gui/framebuffer.c
        src/gui/wayland.c
        src/gui/gui_demo.c
        src/gui/ramfb.c
        src/gui/virtio_input.c
        src/gui/virtio_gpu.c
        ../drivers/video/virtiofb.c
)
list(APPEND KERNEL_SOURCES src/string.c)

# Platform-specific sources (aarch64 QEMU only; the RPI3 set is chosen above)
if(NOT TARGET_PLATFORM STREQUAL "RPI3")
    list(APPEND KERNEL_SOURCES
            src/boot.S
            src/main.c
            src/mmu.c    # identity-mapped MMU bring-up (QEMU virt memory map only)
            src/linux/linux.c   # Linux-ABI user mode: ELF loader + syscalls (userland/README.md)
            src/linux/el0.S     # EL0 entry/exit and trap frame
            src/linux/lx_stubs.S # OS/2 programs as processes: their services (EL0 code)
            src/ramfs.c         # in-memory file system for /TMP
            src/hyp.c           # EL2 hypervisor: stage 2, vCPU run loop, VM command
            src/hyp_entry.S     # EL2 vectors + guest/host world switch
            src/vgic.c          # emulated GICv2 the guest sees
            src/gicv3.c         # host GICv3: timer PPIs -> EL2 (preemption), each CPU's redistributor, SGIs
            src/smp.c           # the other CPUs: PSCI CPU_ON, the big kernel lock
            src/debug_entry.S   # DEBUG's G/P/T: running code until a breakpoint, a step, its return
            src/vm_pl011.c      # emulated PL011 device model
            src/vm_cmd.c        # VM shell command / VM run loop
            src/vm_guest_hello.S  # built-in test guest for VM TEST
            src/vm_guest_fault.S  # built-in fault-attribution guest for VM FAULT
            src/vm_guest_fp_fault.S  # ISV-less (SIMD) fault for VM FAULT FP
            src/vm_guest_vec.S     # vector-state integrity guest for VM VEC
            src/vm_guest_regs.S    # GPR-state integrity guest for VM REGS
            src/vm_guest_sys.S     # EL1 system-register integrity guest for VM SYS
            src/vm_guest_soak.S    # 100-round doorbell soak guest for VM SOAK
            src/vm_guest_preempt.S # preemption-path soak guest for VM PREEMPT
            src/net/virtio_net.c  # network card: virtio-net (virtio-mmio)
            src/net/net.c         # lwIP glue: lan0, DHCP, polling, PING/IFCONFIG/HOST
            src/net/sock.c        # Internet sockets (TCP, UDP) for the Linux-ABI programs
    )
    set(LINKER_SCRIPT ${CMAKE_CURRENT_SOURCE_DIR}/linker.ld)
endif()

else()
    # BeagleBone Black (ARMv7) / BeagleV-Ahead + QEMU_RISCV (RV64): serial-console kernel
    # only - the shared sources below are architecture-neutral C, everything
    # else (MMU, GUI, LX loader, OS/2 API, filesystems) is still AArch64-only.
    set(KERNEL_SOURCES
            src/mem.c
            src/scheduler.c
            src/string.c
            src/stack_protector.c
            src/ns16550.c           # 16550 UART (AM335x UART0 / TH1520 UART0)
            src/beagle_main.c       # kernel_main + serial shell for both boards
            src/vfs.c               # VFS under the OS/2 API
            src/kprintf.c
            src/kio.c
            src/sdhci.c             # microSD (AM335x MMCHS / TH1520 DWC MSHC)
            src/blkdev.c
            src/mbr.c               # MBR partitions (SD cards)
            src/gpt.c
            src/fat32.c             # FAT32 (the cards' boot partition)
            ${CMAKE_SOURCE_DIR}/fs/ext4/ext4.c
            ${CMAKE_SOURCE_DIR}/fs/ext4/ext4_write.c
    )
    if(TARGET_PLATFORM STREQUAL "BBB")
        list(APPEND KERNEL_SOURCES
                src/bbb_boot.S
                src/arm_aeabi.c     # __aeabi_mem* helpers clang emits on ARMv7
        )
        set(LINKER_SCRIPT ${CMAKE_CURRENT_SOURCE_DIR}/bbb_linker.ld)
    else()
        # BeagleV-Ahead and QEMU_RISCV share the RV64 entry code and linker
        # script; only the link address differs (KERNEL_LOAD_ADDR, passed
        # to the script below as a symbol).
        list(APPEND KERNEL_SOURCES src/beaglev_boot.S)
        if(TARGET_PLATFORM STREQUAL "QEMU_RISCV")
            list(APPEND KERNEL_SOURCES src/qemu_pci.c)   # finds sdhci-pci, assigns its BAR
        endif()
        set(LINKER_SCRIPT ${CMAKE_CURRENT_SOURCE_DIR}/beaglev_linker.ld)
    endif()
endif()

# Kernel executable
add_executable(os2warp_kernel ${KERNEL_SOURCES})
if(OS2WARP_UNIXROOT_DEBUG)
    target_compile_definitions(os2warp_kernel PRIVATE UNIXROOT_DEBUG_LOGS)
endif()
if(TARGET os2warp_version)
    add_dependencies(os2warp_kernel os2warp_version)
endif()

target_include_directories(os2warp_kernel PRIVATE
        ${CMAKE_BINARY_DIR}/generated           # os2warp_version.h
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${CMAKE_SOURCE_DIR}/fs/ext4
        ${CMAKE_SOURCE_DIR}/fs/btrfs
        ${CMAKE_SOURCE_DIR}/fs/f2fs
        ${CMAKE_SOURCE_DIR}/fs/hpfs
)

# lwIP: the TCP/IP stack (external/lwip, configured by src/net/lwipopts.h)
if(TARGET_ARCH STREQUAL "aarch64" AND NOT TARGET_PLATFORM STREQUAL "RPI3")
    set(LWIP_DIR ${CMAKE_SOURCE_DIR}/external/lwip/src)
    file(GLOB LWIP_SOURCES ${LWIP_DIR}/core/*.c ${LWIP_DIR}/core/ipv4/*.c ${LWIP_DIR}/core/ipv6/*.c)
    list(APPEND LWIP_SOURCES ${LWIP_DIR}/netif/ethernet.c)
    add_library(lwip STATIC ${LWIP_SOURCES})
    target_include_directories(lwip PUBLIC
            ${LWIP_DIR}/include
            ${CMAKE_CURRENT_SOURCE_DIR}/src/net      # lwipopts.h, arch/cc.h
            ${CMAKE_CURRENT_SOURCE_DIR}/include)
    target_compile_options(lwip PRIVATE -w)          # (its code, as it comes)
    target_link_libraries(os2warp_kernel lwip)
endif()

if(TARGET_PLATFORM STREQUAL "RPI3")
    # kernel8.img links no libraries: every call the prompt makes is in its
    # own source set (see the KERNEL_SOURCES branch above).
elseif(TARGET_ARCH STREQUAL "aarch64")
    target_link_libraries(os2warp_kernel
            os2api
            dos             # DOS command set (calls os2api, not vfs_* directly)
            rexx
            ext4
            btrfs
            f2fs
            hpfs
            usb             # USB stack: USBD + USBXHCD + USBKBD
            hidpi_display   # HiDPI display driver (drivers/display)
    )
    target_compile_definitions(os2warp_kernel PRIVATE HAVE_USB)
else()
    # BeagleBone Black / BeagleV-Ahead: OS/2 API over the VFS, microSD
    # mounted at boot (see beagle_main.c)
    target_link_libraries(os2warp_kernel os2api)
    target_compile_definitions(os2warp_kernel PRIVATE HAVE_OS2API HAVE_SD)
endif()

# Linker options
target_link_options(os2warp_kernel PRIVATE
        -T ${LINKER_SCRIPT}
        -nostdlib
        -static
)
if(TARGET_ARCH STREQUAL "riscv64")
    target_link_options(os2warp_kernel PRIVATE -Wl,--defsym=KERNEL_LOAD_ADDR=${KERNEL_LOAD_ADDR})
endif()

set_target_properties(os2warp_kernel PROPERTIES
        LINK_DEPENDS ${LINKER_SCRIPT}
)

