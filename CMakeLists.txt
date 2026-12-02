cmake_minimum_required(VERSION 3.21 FATAL_ERROR)

# Platform Selection
# Set target platform: QEMU (default), RPI3, BBB (BeagleBone Black),
# BEAGLEV_AHEAD (BeagleV-Ahead) or QEMU_RISCV (QEMU riscv64 "virt")
set(TARGET_PLATFORM "QEMU" CACHE STRING "Target platform: QEMU, RPI3, BBB, BEAGLEV_AHEAD or QEMU_RISCV")
set_property(CACHE TARGET_PLATFORM PROPERTY STRINGS "QEMU" "RPI3" "BBB" "BEAGLEV_AHEAD" "QEMU_RISCV")

# Each platform implies a CPU architecture. QEMU and RPI3 run the full
# AArch64 kernel; BBB (TI AM335x, Cortex-A8) is 32-bit ARMv7-A and
# BEAGLEV_AHEAD (T-Head TH1520, XuanTie C910) is RV64 - those two build a
# serial-console kernel only (kernel/src/beagle_main.c), since the MMU,
# GUI and LX (.EXE/.DLL) pipeline are still AArch64-specific. QEMU_RISCV
# is that same RV64 kernel on QEMU's riscv64 "virt" machine, for running
# and debugging the RISC-V port without a board (make run).
if(TARGET_PLATFORM STREQUAL "QEMU" OR TARGET_PLATFORM STREQUAL "RPI3")
    set(TARGET_ARCH "aarch64")
elseif(TARGET_PLATFORM STREQUAL "BBB")
    set(TARGET_ARCH "arm")
elseif(TARGET_PLATFORM STREQUAL "BEAGLEV_AHEAD" OR TARGET_PLATFORM STREQUAL "QEMU_RISCV")
    set(TARGET_ARCH "riscv64")
else()
    message(FATAL_ERROR "Unknown TARGET_PLATFORM '${TARGET_PLATFORM}' (expected QEMU, RPI3, BBB, BEAGLEV_AHEAD or QEMU_RISCV)")
endif()

# Compiler Selection
set(USE_KCC OFF CACHE BOOL "Use KCC (Kayte C Compiler) instead of clang")
if(USE_KCC AND NOT TARGET_ARCH STREQUAL "aarch64")
    message(FATAL_ERROR "USE_KCC only supports AArch64 platforms (QEMU, RPI3)")
endif()

# Tell CMake this is a bare-metal target (suppresses host OS linker flags)
set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR ${TARGET_ARCH})

# Prevent CMake from testing the cross-compiler with a host-style link
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

project(OS2WarpARM64 LANGUAGES C ASM)
option(OS2WARP_UNIXROOT_DEBUG "Log each UNIXROOT directory setup result" OFF)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

# Platform detection
if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
    set(HOST_PLATFORM "Linux")
elseif(CMAKE_HOST_SYSTEM_NAME STREQUAL "Darwin")
    set(HOST_PLATFORM "macOS")
else()
    set(HOST_PLATFORM "Unknown")
    message(WARNING "Unknown host platform: ${CMAKE_HOST_SYSTEM_NAME}")
endif()

message(STATUS "Host platform: ${HOST_PLATFORM}")

# Toolchain compiler family
# CMAKE_C_COMPILER_ID reflects whichever compiler ended up configured: clang
# by default, or GNU when a GCC-based cross-toolchain was supplied via
# -DCMAKE_TOOLCHAIN_FILE=cmake/arm64-baremetal-toolchain.cmake (which sets
# CMAKE_C_COMPILER to aarch64-*-gcc before this project() call runs). Several
# flags/tools below (clang's -target, LLVM's ar/ranlib/nm/lld) apply only to
# the clang path and are skipped for a GCC-based toolchain.
if(CMAKE_C_COMPILER_ID STREQUAL "Clang")
    set(USING_CLANG_TOOLCHAIN TRUE)
else()
    set(USING_CLANG_TOOLCHAIN FALSE)
    message(STATUS "Detected ${CMAKE_C_COMPILER_ID} toolchain: ${CMAKE_C_COMPILER}")
endif()

# KCC (Kayte C Compiler) Integration
if(USE_KCC)
    message(STATUS "Using KCC (Kayte C Compiler) for ARM64 cross-compilation")

    # Build KCC as an external project
    include(ExternalProject)

    set(KCC_SOURCE_DIR ${CMAKE_BINARY_DIR}/kcc-src)
    set(KCC_BUILD_DIR ${CMAKE_BINARY_DIR}/kcc-build)
    set(KCC_INSTALL_DIR ${CMAKE_BINARY_DIR}/kcc-install)

    ExternalProject_Add(kcc_compiler
            GIT_REPOSITORY https://github.com/ringsce/kcc.git
            GIT_TAG master
            SOURCE_DIR ${KCC_SOURCE_DIR}
            BINARY_DIR ${KCC_BUILD_DIR}
            INSTALL_DIR ${KCC_INSTALL_DIR}

            # Configure step - try CMake first, then fallback to Makefile
            CONFIGURE_COMMAND
            ${CMAKE_COMMAND} -E echo "Configuring KCC..." &&
    (
            ${CMAKE_COMMAND} ${KCC_SOURCE_DIR} -B ${KCC_BUILD_DIR} ||
            ${CMAKE_COMMAND} -E echo "No CMakeLists.txt found, will use Makefile"
    )

            # Build step
            BUILD_COMMAND
            ${CMAKE_COMMAND} -E echo "Building KCC..." &&
    (
            ${CMAKE_COMMAND} --build ${KCC_BUILD_DIR} ||
            make -C ${KCC_SOURCE_DIR} ||
            ${CMAKE_COMMAND} -E echo "Warning: KCC build may have failed"
    )

            # Install step
            INSTALL_COMMAND
            ${CMAKE_COMMAND} -E make_directory ${KCC_INSTALL_DIR}/bin &&
    (
            ${CMAKE_COMMAND} -E copy ${KCC_BUILD_DIR}/kcc ${KCC_INSTALL_DIR}/bin/kcc ||
            ${CMAKE_COMMAND} -E copy ${KCC_SOURCE_DIR}/kcc ${KCC_INSTALL_DIR}/bin/kcc ||
            ${CMAKE_COMMAND} -E copy ${KCC_SOURCE_DIR}/bin/kcc ${KCC_INSTALL_DIR}/bin/kcc ||
            ${CMAKE_COMMAND} -E echo "Warning: Could not find kcc binary"
    )

            BUILD_ALWAYS FALSE
            LOG_DOWNLOAD TRUE
            LOG_CONFIGURE TRUE
            LOG_BUILD TRUE
            LOG_INSTALL TRUE
    )

    set(KCC_BINARY ${KCC_INSTALL_DIR}/bin/kcc)
    set(CMAKE_C_COMPILER ${KCC_BINARY} CACHE FILEPATH "KCC compiler" FORCE)
    set(CMAKE_ASM_COMPILER ${KCC_BINARY} CACHE FILEPATH "KCC assembler" FORCE)

    message(STATUS "KCC will be built at: ${KCC_BINARY}")

    # Target flags for KCC.
    set(ARCH_FLAGS
            -target aarch64-none-elf
            -mcpu=cortex-a72
            -ffreestanding
            -fno-builtin
            -nostdlib
            ${PLATFORM_DEFINES}
    )

else()
    # Default: Use clang
    message(STATUS "Using clang for cross-compilation")

    if(NOT CMAKE_C_COMPILER)
        find_program(CLANG_EXECUTABLE NAMES clang)
        if(CLANG_EXECUTABLE)
            set(CMAKE_C_COMPILER ${CLANG_EXECUTABLE} CACHE FILEPATH "C compiler")
            set(CMAKE_ASM_COMPILER ${CLANG_EXECUTABLE} CACHE FILEPATH "ASM compiler")
            message(STATUS "Using clang: ${CLANG_EXECUTABLE}")
        else()
            message(FATAL_ERROR "clang not found! Install with: brew install llvm (macOS) or apt install clang (Linux)")
        endif()
    endif()

    # Clang-specific flags
    set(ARCH_FLAGS
            -target aarch64-none-elf
            -mcpu=cortex-a72
            -mstrict-align
            -ffreestanding
            -fno-builtin
            -fno-stack-protector
            -fno-pie
            -fno-pic
            -nostdlib
            -nostdinc
            ${PLATFORM_DEFINES}
    )
endif()

# Platform-Specific Configuration
if(TARGET_PLATFORM STREQUAL "RPI3")
    # Raspberry Pi 3+ Configuration
    set(PLATFORM_DEFINES
            -DPLATFORM_RPI3
            -DUART_BASE=0x3F201000
            -DBCM2837_PERI_BASE=0x3F000000
            # The Arasan EMMC (standard SDHCI) - where the card is by
            # default, in QEMU's raspi3b and on real hardware.
            -DSD_BASE=0x3F300000
            -DSD_BASE_CLK_HZ=250000000
    )
    set(KERNEL_LOAD_ADDR "0x80000")
    set(PLATFORM_NAME "Raspberry Pi 3+")
    set(KERNEL_IMAGE "kernel8.img")

elseif(TARGET_PLATFORM STREQUAL "BBB")
    # BeagleBone Black (TI AM335x, ARM Cortex-A8). U-Boot's `bootz` hands
    # over in SVC mode with the MMU and caches off (see kernel/src/bbb_boot.S);
    # 0x82000000 is the stock BeagleBone ${loadaddr}, clear of U-Boot, which
    # relocates itself to the top of the 512 MB of DDR at 0x80000000.
    set(PLATFORM_DEFINES
            -DPLATFORM_BBB
            -DUART_BASE=0x44E09000
            -DUART_REG_SHIFT=2
            -DSD_HOST_AM335X_MMCHS          # microSD: MMCHS0, 96 MHz functional clock
            -DSD_BASE=0x48060000
            -DSD_BASE_CLK_HZ=96000000
    )
    set(KERNEL_LOAD_ADDR "0x82000000")
    set(PLATFORM_NAME "BeagleBone Black")
    set(KERNEL_IMAGE "os2warp-bbb.img")

elseif(TARGET_PLATFORM STREQUAL "BEAGLEV_AHEAD")
    # BeagleV-Ahead (T-Head TH1520, 4x XuanTie C910 RV64GC). DDR starts at
    # 0x0 with OpenSBI in the first 2 MB; U-Boot's `booti` enters the
    # kernel in S-mode at DDR base + the image header's text_offset
    # (0x200000, same slot as Linux - see kernel/src/beaglev_boot.S).
    set(PLATFORM_DEFINES
            -DPLATFORM_BEAGLEV_AHEAD
            -DUART_BASE=0xFFE7014000
            -DUART_REG_SHIFT=2
            -DSD_BASE=0xFFE7090000          # microSD: SDIO0 (DWC MSHC), 198 MHz
            -DSD_BASE_CLK_HZ=198000000
    )
    set(KERNEL_LOAD_ADDR "0x00200000")
    set(PLATFORM_NAME "BeagleV-Ahead")
    set(KERNEL_IMAGE "os2warp-beaglev-ahead.img")

elseif(TARGET_PLATFORM STREQUAL "QEMU_RISCV")
    # QEMU riscv64 "virt": the BeagleV-Ahead kernel on emulated hardware.
    # OpenSBI (-bios default) enters S-mode at DRAM base (0x80000000) + the
    # image header's 2 MB text_offset, like booti does on the board. The
    # console is virt's ns16550a (byte-spaced registers); the SD card sits
    # behind a PCI sdhci-pci controller whose BAR0 kernel/src/qemu_pci.c
    # assigns to SD_BASE, inside virt's PCI MMIO window.
    set(PLATFORM_DEFINES
            -DPLATFORM_QEMU_RISCV
            -DUART_BASE=0x10000000
            -DUART_REG_SHIFT=0
            -DSD_BASE=0x40000000
            -DSD_BASE_CLK_HZ=52000000
    )
    set(KERNEL_LOAD_ADDR "0x80200000")
    set(PLATFORM_NAME "QEMU RISC-V virt")
    set(KERNEL_IMAGE "os2warp-qemu-riscv.img")

else()
    # QEMU virt (the default)
    set(PLATFORM_DEFINES
            -DPLATFORM_QEMU
            -DUART_BASE=0x09000000
    )
    set(KERNEL_LOAD_ADDR "0x40000000")
    set(PLATFORM_NAME "QEMU virt")
    set(KERNEL_IMAGE "os2warp.img")
endif()
message(STATUS "Target: ${PLATFORM_NAME}, ${KERNEL_IMAGE} at ${KERNEL_LOAD_ADDR}")

# Explicitly set objcopy (use llvm-objcopy for clang, objcopy for KCC)
if(USE_KCC)
    find_program(CMAKE_OBJCOPY
            NAMES
            aarch64-none-elf-objcopy
            aarch64-linux-gnu-objcopy
            objcopy
            PATHS
            /usr/bin
            /usr/local/bin
            REQUIRED
    )
else()
    find_program(CMAKE_OBJCOPY
            NAMES
            llvm-objcopy
            llvm-objcopy-17
            llvm-objcopy-16
            llvm-objcopy-15
            PATHS
            /opt/homebrew/opt/llvm/bin
            /usr/local/opt/llvm/bin
            /usr/bin
            /usr/local/bin
            REQUIRED
    )
endif()

# Explicitly set objcopy (use llvm-objcopy for clang)
find_program(CMAKE_OBJCOPY
        NAMES
        llvm-objcopy
        llvm-objcopy-17
        llvm-objcopy-16
        llvm-objcopy-15
        PATHS
        /opt/homebrew/opt/llvm/bin
        /usr/local/opt/llvm/bin
        /usr/bin
        /usr/local/bin
        REQUIRED
)
message(STATUS "objcopy: ${CMAKE_OBJCOPY}")

# nm + python3 (for computing LX entry-point offsets)
if(USING_CLANG_TOOLCHAIN)
    find_program(LLVM_NM_EXECUTABLE
            NAMES llvm-nm llvm-nm-17 llvm-nm-16 llvm-nm-15
            PATHS /opt/homebrew/opt/llvm/bin /usr/local/opt/llvm/bin /usr/bin /usr/local/bin
            REQUIRED
    )
else()
    # Use the GCC cross-toolchain's own nm (matching CMAKE_C_COMPILER's
    # directory/prefix, e.g. aarch64-none-elf-gcc -> aarch64-none-elf-nm)
    # rather than llvm-nm, which may not be installed at all.
    get_filename_component(TOOLCHAIN_BIN_DIR ${CMAKE_C_COMPILER} DIRECTORY)
    get_filename_component(TOOLCHAIN_CC_NAME ${CMAKE_C_COMPILER} NAME)
    string(REGEX REPLACE "gcc$" "nm" TOOLCHAIN_NM_NAME "${TOOLCHAIN_CC_NAME}")
    find_program(LLVM_NM_EXECUTABLE
            NAMES ${TOOLCHAIN_NM_NAME} nm
            PATHS ${TOOLCHAIN_BIN_DIR}
            REQUIRED
    )
endif()
find_program(Python3_EXECUTABLE NAMES python3 REQUIRED)
message(STATUS "nm: ${LLVM_NM_EXECUTABLE}")
message(STATUS "python3: ${Python3_EXECUTABLE}")

if(USING_CLANG_TOOLCHAIN)
    # Explicitly set ar/ranlib (system ar/ranlib only understand Mach-O and
    # silently produce broken archives out of ELF .o files, which then drop
    # symbols at final link time). CMAKE_AR/CMAKE_RANLIB are pre-populated by
    # CMake's own compiler-ABI detection during project(), so a plain
    # find_program() is a no-op here, so it must be forced.
    find_program(LLVM_AR_EXECUTABLE
            NAMES llvm-ar llvm-ar-17 llvm-ar-16 llvm-ar-15
            PATHS /opt/homebrew/opt/llvm/bin /usr/local/opt/llvm/bin /usr/bin /usr/local/bin
            REQUIRED
    )
    find_program(LLVM_RANLIB_EXECUTABLE
            NAMES llvm-ranlib llvm-ranlib-17 llvm-ranlib-16 llvm-ranlib-15
            PATHS /opt/homebrew/opt/llvm/bin /usr/local/opt/llvm/bin /usr/bin /usr/local/bin
            REQUIRED
    )
    set(CMAKE_AR ${LLVM_AR_EXECUTABLE} CACHE FILEPATH "archiver" FORCE)
    set(CMAKE_RANLIB ${LLVM_RANLIB_EXECUTABLE} CACHE FILEPATH "ranlib" FORCE)
    # project()'s compiler-ABI detection already created CMAKE_AR/CMAKE_RANLIB as normal
    # (non-cache) variables; the CACHE FORCE above updates the cache entry but does not
    # clear that shadow, so plain ${CMAKE_AR} reads here and in every add_subdirectory()
    # below would still resolve to the old system ar/ranlib. Set the normal variable too.
    set(CMAKE_AR "${LLVM_AR_EXECUTABLE}")
    set(CMAKE_RANLIB "${LLVM_RANLIB_EXECUTABLE}")
else()
    # A GCC cross-toolchain's own ar/ranlib (matching its compiler prefix) is
    # already ELF-aware and correctly auto-detected by CMake's compiler-ABI
    # detection during project() above - no override needed.
endif()
message(STATUS "ar: ${CMAKE_AR}")
message(STATUS "ranlib: ${CMAKE_RANLIB}")

# Per-architecture target triple and CPU flags
if(TARGET_ARCH STREQUAL "arm")
    # Cortex-A8 has neither a hardware divider nor (with bootz's MMU-off
    # handoff) any memory type that allows unaligned access. Soft-float
    # avoids having to enable VFP/NEON in bbb_boot.S before C code runs.
    set(ARCH_TRIPLE armv7a-none-eabi)
    set(ARCH_CPU_FLAGS
            -mcpu=cortex-a8
            -marm
            -mfloat-abi=soft
            -mno-unaligned-access
            -fno-unwind-tables
            -fno-asynchronous-unwind-tables
    )
elseif(TARGET_ARCH STREQUAL "riscv64")
    # No F/D: sstatus.FS stays Off, so the kernel never touches FP state.
    # -mno-relax: beaglev_boot.S doesn't set up gp for linker relaxation.
    set(ARCH_TRIPLE riscv64-unknown-elf)
    set(ARCH_CPU_FLAGS
            -march=rv64imac_zicsr_zifencei
            -mabi=lp64
            -mcmodel=medany
            -mno-relax
    )
else()
    set(ARCH_TRIPLE aarch64-none-elf)
    set(ARCH_CPU_FLAGS
            -mcpu=cortex-a72
            -mstrict-align
    )
endif()

# Cross-compiler flags
if(USING_CLANG_TOOLCHAIN)
    set(ARCH_FLAGS
            -target ${ARCH_TRIPLE}
            ${ARCH_CPU_FLAGS}
            -ffreestanding
            -fno-builtin
            -fstack-protector-strong
            -fno-pie
            -fno-pic
            -nostdlib
            -nostdinc
            ${PLATFORM_DEFINES}
    )
else()
    # A GCC cross-toolchain's compiler binary is already architecture-specific
    # (aarch64-none-elf-gcc), unlike clang which is retargeted per invocation
    # via -target - so no -target flag here.
    set(ARCH_FLAGS
            ${ARCH_CPU_FLAGS}
            -ffreestanding
            -fno-builtin
            -fstack-protector-strong
            -fno-pie
            -fno-pic
            -nostdlib
            -nostdinc
            ${PLATFORM_DEFINES}
    )
endif()

set(WARN_FLAGS
        -Wall -Wextra -Wpedantic
        -Wno-unused-parameter
)

set(OPT_FLAGS -O2 -g)

add_compile_options(${ARCH_FLAGS} ${WARN_FLAGS} ${OPT_FLAGS})
if(USING_CLANG_TOOLCHAIN)
    # -fuse-ld=lld: the freestanding aarch64-none-elf target needs a linker that
    # understands GNU linker scripts (-T). macOS's default cc/ld64 driver rejects
    # -T/-Bstatic/-EL outright, so force LLVM's lld (works with both Apple clang
    # and Homebrew clang, and with system clang/lld on Linux).
    add_link_options(${ARCH_FLAGS} -nostdlib -fuse-ld=lld)
else()
    # The GCC cross-toolchain's own linker already understands -T GNU linker
    # scripts; no -fuse-ld override needed.
    add_link_options(${ARCH_FLAGS} -nostdlib)
endif()

# Clang-only pieces of a few standalone compile/link invocations further
# below (the LX toolchain, CMD.EXE) that don't go through ARCH_FLAGS/
# add_link_options: -target retargets clang per-invocation, and -fuse-ld=lld
# forces LLVM's linker - neither applies to a GCC cross-toolchain (its
# compiler binary is already architecture-specific, and it ships its own
# linker), same reasoning as above.
if(USING_CLANG_TOOLCHAIN)
    set(LX_TARGET_FLAGS -target aarch64-none-elf)
    set(LX_LINKER_FLAGS -fuse-ld=lld)
else()
    set(LX_TARGET_FLAGS "")
    set(LX_LINKER_FLAGS "")
endif()

include_directories(
        ${CMAKE_SOURCE_DIR}/kernel/include
        ${CMAKE_SOURCE_DIR}/fs/ext4          # IFS ext4 driver
)

# Sub-projects
add_subdirectory(bootloader)
# The build's version (git describe, the date): generated/os2warp_version.h
add_custom_target(os2warp_version ALL
        COMMAND ${CMAKE_COMMAND} -DOUT=${CMAKE_BINARY_DIR}/generated/os2warp_version.h
                -DSRC=${CMAKE_SOURCE_DIR} -P ${CMAKE_SOURCE_DIR}/cmake/version.cmake
        BYPRODUCTS ${CMAKE_BINARY_DIR}/generated/os2warp_version.h
        COMMENT "Build version")
add_subdirectory(kernel)
if(TARGET_ARCH STREQUAL "aarch64")
    # DOS commands, REXX and the filesystem drivers are only linked into
    # the AArch64 kernel so far (see kernel/CMakeLists.txt).
    add_subdirectory(rexx)
    add_subdirectory(os2api)
    add_subdirectory(dos)
    add_subdirectory(fs)
    # xHCI, keyboard, mouse/tablet and mass storage
    add_subdirectory(drivers/usb)
    # HiDPI display driver: scaling, EDID/DDC, firmware handoff, blitter
    add_subdirectory(drivers/display)
else()
    # The BeagleBone Black and BeagleV-Ahead kernels link the OS/2 API
    # (DosOpen, DosRead, KernVMAlloc, ...) on top of the VFS, with no
    # filesystem mounted yet.
    add_subdirectory(os2api)
endif()
# Kayte host tool (FreePascal) - a build-machine tool, not freestanding code
add_subdirectory(kayte)

# Make kernel depend on KCC if using KCC
if(USE_KCC)
    add_dependencies(os2warp_kernel kcc_compiler)
endif()

# Begin AArch64-only section: the LX tools, the KCC/LX app pipeline,
# DOSCALLS.DLL, CMD.EXE and KAYTEVM.EXE. LX images here carry ARM64 code
# and are loaded by the AArch64 kernel's LX loader, so none of this is
# built for BBB or BEAGLEV_AHEAD. Ends at "End AArch64-only section" below.
if(TARGET_ARCH STREQUAL "aarch64")

# The lx tools run on the build machine, so a cross build builds them
# with the host compiler as a separate ExternalProject.

if(CMAKE_CROSSCOMPILING)
    include(ExternalProject)

    if(APPLE)
        set(HOST_C_COMPILER "/usr/bin/cc")
        set(HOST_CXX_COMPILER "/usr/bin/c++")
    else()
        set(HOST_C_COMPILER "gcc")
        set(HOST_CXX_COMPILER "g++")
    endif()

    ExternalProject_Add(lx_host_tools
            SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/lx
            BINARY_DIR ${CMAKE_CURRENT_BINARY_DIR}/lx-host-build
            CMAKE_ARGS
            -DCMAKE_BUILD_TYPE=Release
            -DCMAKE_C_COMPILER=${HOST_C_COMPILER}
            -DCMAKE_CXX_COMPILER=${HOST_CXX_COMPILER}
            -DCMAKE_MAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}
            BUILD_ALWAYS FALSE
            INSTALL_COMMAND ""
            LOG_BUILD TRUE
    )

    set(LXBUILD ${CMAKE_CURRENT_BINARY_DIR}/lx-host-build/lxbuild CACHE FILEPATH "Path to lxbuild tool")
    set(MAKEEXE ${CMAKE_CURRENT_BINARY_DIR}/lx-host-build/makeexe CACHE FILEPATH "Path to makeexe tool")
    set(MAKEDLL ${CMAKE_CURRENT_BINARY_DIR}/lx-host-build/makedll CACHE FILEPATH "Path to makedll tool")

else()
    add_subdirectory(lx)

    set(LXBUILD ${CMAKE_CURRENT_BINARY_DIR}/lx/lxbuild CACHE FILEPATH "Path to lxbuild tool")
    set(MAKEEXE ${CMAKE_CURRENT_BINARY_DIR}/lx/makeexe CACHE FILEPATH "Path to makeexe tool")
    set(MAKEDLL ${CMAKE_CURRENT_BINARY_DIR}/lx/makedll CACHE FILEPATH "Path to makedll tool")
endif()

# Every LX app links at this fixed address (lx/lx_app.ld) so the kernel's
# built-in loader (kernel/include/lx_loader.h) can copy pages verbatim with
# no relocation. Must match LX_LOAD_BASE there. Set unconditionally (not
# just under the KCC block below) since the CMD.EXE target also needs it.
set(LX_APP_LD ${CMAKE_SOURCE_DIR}/lx/lx_app.ld)
set(LX_LOAD_BASE_HEX 0x48000000)

# DLLs link at their own fixed address (lx/lx_dll.ld): the EXE that loads
# one (kernel/src/lx_dll_loader.c) already sits at LX_LOAD_BASE. Must
# match LX_DLL_LOAD_BASE in kernel/include/lx_dll_loader.h.
set(LX_DLL_LD ${CMAKE_SOURCE_DIR}/lx/lx_dll.ld)
set(LX_DLL_LOAD_BASE_HEX 0x4A000000)
set(LX_ENTRY_OFFSET_SCRIPT ${CMAKE_SOURCE_DIR}/lx/lx_entry_offset.py)
set(LX_EXPORT_OFFSETS_SCRIPT ${CMAKE_SOURCE_DIR}/lx/lx_export_offsets.py)

# KCC as a host tool, for LX programs compiled with it. This is separate
# from USE_KCC (KCC compiling the kernel, which it can't do yet): KCC
# --bare-metal writes the assembly, clang/lld assemble and link it, and
# makeexe/makedll wrap the machine code as an LX .EXE or .DLL.
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/tools/kcc/CMakeLists.txt)
    include(ExternalProject)

    if(NOT DEFINED HOST_C_COMPILER)
        if(APPLE)
            set(HOST_C_COMPILER "/usr/bin/cc")
            set(HOST_CXX_COMPILER "/usr/bin/c++")
        else()
            set(HOST_C_COMPILER "gcc")
            set(HOST_CXX_COMPILER "g++")
        endif()
    endif()

    ExternalProject_Add(kcc_host_tool
            SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/tools/kcc
            BINARY_DIR ${CMAKE_CURRENT_BINARY_DIR}/kcc-host-build
            CMAKE_ARGS
            -DCMAKE_BUILD_TYPE=Release
            -DCMAKE_C_COMPILER=${HOST_C_COMPILER}
            -DCMAKE_CXX_COMPILER=${HOST_CXX_COMPILER}
            -DCMAKE_MAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}
            -DBUILD_SATURN_TOOLS=OFF
            -DBUILD_GCC_SH2=OFF
            -DINSTALL_GCC_SH2=OFF
            BUILD_ALWAYS FALSE
            INSTALL_COMMAND ""
            LOG_BUILD TRUE
    )

    set(KCC_BINARY ${CMAKE_CURRENT_BINARY_DIR}/kcc-host-build/bin/kcc CACHE FILEPATH "Path to host kcc tool")
    message(STATUS "KCC host tool (LX app pipeline) will be built at: ${KCC_BINARY}")

    # add_lx_executable(name source.c): name.EXE, entered at `main`
    # (looked up in the ELF; it isn't necessarily at offset 0).
    function(add_lx_executable NAME SOURCE)
        get_filename_component(SOURCE_ABS ${SOURCE} ABSOLUTE)
        set(OUT_DIR ${CMAKE_CURRENT_BINARY_DIR})
        set(ASM_FILE ${OUT_DIR}/${NAME}.s)
        set(ELF_FILE ${OUT_DIR}/${NAME}.elf)
        set(CODE_BIN_FILE ${OUT_DIR}/${NAME}.code.bin)
        set(DATA_BIN_FILE ${OUT_DIR}/${NAME}.data.bin)
        set(EXE_FILE ${OUT_DIR}/${NAME}.EXE)

        add_custom_command(
                OUTPUT ${EXE_FILE}
                COMMAND ${KCC_BINARY} --bare-metal -S ${SOURCE_ABS} -o ${OUT_DIR}/${NAME}
                COMMAND ${CMAKE_C_COMPILER} ${LX_TARGET_FLAGS} -mcpu=cortex-a72
                        -nostdlib ${LX_LINKER_FLAGS} -T ${LX_APP_LD}
                        -o ${ELF_FILE} ${ASM_FILE}
                # Code and data are extracted separately: lx_app.ld puts
                # data at the 2 MB W^X split (LX_CODE_REGION_SIZE), and one
                # objcopy -O binary would fill the gap with zeros.
                COMMAND ${CMAKE_OBJCOPY} -O binary --only-section=.text --only-section=.rodata ${ELF_FILE} ${CODE_BIN_FILE}
                COMMAND ${CMAKE_OBJCOPY} -O binary --only-section=.data --only-section=.bss ${ELF_FILE} ${DATA_BIN_FILE}
                COMMAND bash -c "\"${MAKEEXE}\" \"${CODE_BIN_FILE}\" \"${DATA_BIN_FILE}\" \"${EXE_FILE}\" $(\"${Python3_EXECUTABLE}\" \"${LX_ENTRY_OFFSET_SCRIPT}\" \"${ELF_FILE}\" main ${LX_LOAD_BASE_HEX} \"${LLVM_NM_EXECUTABLE}\")"
                DEPENDS ${SOURCE_ABS} ${LX_APP_LD} kcc_host_tool lx_host_tools
                WORKING_DIRECTORY ${OUT_DIR}
                COMMENT "Building LX executable ${NAME}.EXE (KCC -> LX) from ${SOURCE}"
                VERBATIM
        )
        add_custom_target(${NAME}_lxexe ALL DEPENDS ${EXE_FILE})
        add_dependencies(${NAME}_lxexe kcc_host_tool lx_host_tools)
    endfunction()

    # add_lx_library(name source.c EXPORTS export1 ...): name.DLL, each
    # export's offset looked up in the ELF (lx_export_offsets.py).
    function(add_lx_library NAME SOURCE)
        cmake_parse_arguments(LXLIB "" "" "EXPORTS" ${ARGN})
        # A CMake list has ';' between items, which bash -c below would
        # take as command separators.
        list(JOIN LXLIB_EXPORTS " " LXLIB_EXPORTS)
        get_filename_component(SOURCE_ABS ${SOURCE} ABSOLUTE)
        set(OUT_DIR ${CMAKE_CURRENT_BINARY_DIR})
        set(ASM_FILE ${OUT_DIR}/${NAME}.s)
        set(ELF_FILE ${OUT_DIR}/${NAME}.elf)
        set(CODE_BIN_FILE ${OUT_DIR}/${NAME}.code.bin)
        set(DATA_BIN_FILE ${OUT_DIR}/${NAME}.data.bin)
        set(DLL_FILE ${OUT_DIR}/${NAME}.DLL)

        add_custom_command(
                OUTPUT ${DLL_FILE}
                COMMAND ${KCC_BINARY} --bare-metal -S ${SOURCE_ABS} -o ${OUT_DIR}/${NAME}
                COMMAND ${CMAKE_C_COMPILER} ${LX_TARGET_FLAGS} -mcpu=cortex-a72
                        -nostdlib ${LX_LINKER_FLAGS} -T ${LX_APP_LD}
                        -o ${ELF_FILE} ${ASM_FILE}
                COMMAND ${CMAKE_OBJCOPY} -O binary --only-section=.text --only-section=.rodata ${ELF_FILE} ${CODE_BIN_FILE}
                COMMAND ${CMAKE_OBJCOPY} -O binary --only-section=.data --only-section=.bss ${ELF_FILE} ${DATA_BIN_FILE}
                COMMAND bash -c "\"${MAKEDLL}\" \"${CODE_BIN_FILE}\" \"${DATA_BIN_FILE}\" \"${DLL_FILE}\" ${NAME} $(\"${Python3_EXECUTABLE}\" \"${LX_EXPORT_OFFSETS_SCRIPT}\" \"${ELF_FILE}\" ${LX_LOAD_BASE_HEX} ${LXLIB_EXPORTS} -- \"${LLVM_NM_EXECUTABLE}\")"
                DEPENDS ${SOURCE_ABS} ${LX_APP_LD} kcc_host_tool lx_host_tools
                WORKING_DIRECTORY ${OUT_DIR}
                COMMENT "Building LX library ${NAME}.DLL (KCC -> LX) from ${SOURCE}"
                VERBATIM
        )
        add_custom_target(${NAME}_lxdll ALL DEPENDS ${DLL_FILE})
        add_dependencies(${NAME}_lxdll kcc_host_tool lx_host_tools)
    endfunction()

    # Built in every build, so a broken KCC pipeline shows up.
    if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/tools/kcc/examples/hello_min.c)
        add_lx_executable(HELLO ${CMAKE_CURRENT_SOURCE_DIR}/tools/kcc/examples/hello_min.c)
        add_lx_library(HELLODLL ${CMAKE_CURRENT_SOURCE_DIR}/tools/kcc/examples/hello_min.c EXPORTS main)
    endif()
else()
    message(STATUS "tools/kcc not found: LX application toolchain (add_lx_executable/add_lx_library) disabled")
endif()

# HELLO.EXE embedded in the kernel: RUNTEST runs it with lx_exec_image()
# and prints what its main() returned, testing the LX loader without a
# disk (tools/kcc/examples/hello_min.c).
if(TARGET HELLO_lxexe)
    set(HELLO_EXE_PATH ${CMAKE_CURRENT_BINARY_DIR}/HELLO.EXE)
    set(LX_TEST_PAYLOAD_S ${CMAKE_CURRENT_BINARY_DIR}/lx_test_payload.S)
    set(LX_TEST_PAYLOAD_TEMPLATE ${CMAKE_CURRENT_BINARY_DIR}/lx_test_payload.configured.S)
    configure_file(${CMAKE_SOURCE_DIR}/kernel/src/lx_test_payload.S.in ${LX_TEST_PAYLOAD_TEMPLATE} @ONLY)

    # The .S only .incbin's HELLO.EXE, so nothing makes it depend on the
    # file's contents (OBJECT_DEPENDS didn't, for an ASM source). Copying
    # it through a custom command that depends on HELLO.EXE does.
    add_custom_command(
            OUTPUT ${LX_TEST_PAYLOAD_S}
            COMMAND ${CMAKE_COMMAND} -E copy ${LX_TEST_PAYLOAD_TEMPLATE} ${LX_TEST_PAYLOAD_S}
            DEPENDS ${LX_TEST_PAYLOAD_TEMPLATE} ${HELLO_EXE_PATH}
            COMMENT "Refreshing lx_test_payload.S (tracks HELLO.EXE)"
    )

    # An OBJECT library in this directory: target_sources() on
    # os2warp_kernel (kernel/CMakeLists.txt) doesn't see this directory's
    # custom command.
    add_library(lx_test_payload OBJECT ${LX_TEST_PAYLOAD_S})
    target_link_libraries(os2warp_kernel lx_test_payload)
    add_dependencies(os2warp_kernel HELLO_lxexe)
    target_compile_definitions(os2warp_kernel PRIVATE LX_HAS_TEST_PAYLOAD=1)
endif()

# add_lx_dll(name SOURCES src1.c ... EXPORTS export1 ...)
# add_lx_library() with clang instead of KCC: name.DLL linked at
# LX_DLL_LOAD_BASE, with an entry table and resident names that
# kernel/src/lx_dll_loader.c resolves by name (os2api/os2_api_import.c
# does that with DOSCALLS.DLL).
function(add_lx_dll NAME)
    cmake_parse_arguments(LXDLL "" "" "SOURCES;EXPORTS" ${ARGN})
    # A CMake list has ';' between items, which bash -c below would take
    # as command separators.
    list(JOIN LXDLL_EXPORTS " " LXDLL_EXPORTS)
    set(OUT_DIR ${CMAKE_CURRENT_BINARY_DIR})
    set(ELF_FILE ${OUT_DIR}/${NAME}.elf)
    set(CODE_BIN_FILE ${OUT_DIR}/${NAME}.code.bin)
    set(DATA_BIN_FILE ${OUT_DIR}/${NAME}.data.bin)
    set(DLL_FILE ${OUT_DIR}/${NAME}.DLL)

    add_custom_command(
            OUTPUT ${DLL_FILE}
            COMMAND ${CMAKE_C_COMPILER} ${ARCH_FLAGS}
            -fno-stack-protector
            -I${CMAKE_CURRENT_SOURCE_DIR}/kernel/include
            -I${CMAKE_CURRENT_SOURCE_DIR}/fs/ext4
            -I${CMAKE_CURRENT_SOURCE_DIR}/fs/btrfs
            -I${CMAKE_CURRENT_SOURCE_DIR}/os2api
            -I${CMAKE_CURRENT_SOURCE_DIR}/dos
            ${LX_LINKER_FLAGS} -T ${LX_DLL_LD}
            -o ${ELF_FILE}
            ${LXDLL_SOURCES}
            # Code and data separately (the 2 MB W^X split, as above:
            # LX_DLL_CODE_REGION_SIZE).
            COMMAND ${CMAKE_OBJCOPY} -O binary --only-section=.text --only-section=.rodata ${ELF_FILE} ${CODE_BIN_FILE}
            COMMAND ${CMAKE_OBJCOPY} -O binary --only-section=.data --only-section=.bss ${ELF_FILE} ${DATA_BIN_FILE}
            COMMAND bash -c "\"${MAKEDLL}\" \"${CODE_BIN_FILE}\" \"${DATA_BIN_FILE}\" \"${DLL_FILE}\" ${NAME} $(\"${Python3_EXECUTABLE}\" \"${LX_EXPORT_OFFSETS_SCRIPT}\" \"${ELF_FILE}\" ${LX_DLL_LOAD_BASE_HEX} ${LXDLL_EXPORTS} -- \"${LLVM_NM_EXECUTABLE}\")"
            DEPENDS ${LXDLL_SOURCES} ${LX_DLL_LD}
            WORKING_DIRECTORY ${OUT_DIR}
            COMMENT "Building LX DLL ${NAME}.DLL"
            VERBATIM
    )
    add_custom_target(${NAME}_lxdll ALL DEPENDS ${DLL_FILE})
    add_dependencies(${NAME}_lxdll lx_host_tools)
endfunction()

# DOSCALLS.DLL: os2api/ (DosOpen, DosRead, KernVMAlloc, ...), exporting
# what os2api/os2_api.h declares. It carries its own copy of the VFS,
# block and file system code, set up on the first Dos* call that needs it
# (os2_api_ensure_init() in os2_api.c), so programs don't initialize it,
# as on OS/2.
set(DOSCALLS_DLL_SOURCES
        ${CMAKE_CURRENT_SOURCE_DIR}/os2api/os2_api.c
        ${CMAKE_CURRENT_SOURCE_DIR}/kernel/src/vfs.c
        ${CMAKE_CURRENT_SOURCE_DIR}/kernel/src/blkdev.c
        ${CMAKE_CURRENT_SOURCE_DIR}/kernel/src/gpt.c
        ${CMAKE_CURRENT_SOURCE_DIR}/kernel/src/mbr.c
        ${CMAKE_CURRENT_SOURCE_DIR}/kernel/src/fat32.c
        ${CMAKE_CURRENT_SOURCE_DIR}/kernel/src/string.c
        ${CMAKE_CURRENT_SOURCE_DIR}/kernel/src/kprintf.c
        ${CMAKE_CURRENT_SOURCE_DIR}/kernel/src/kio.c
        ${CMAKE_CURRENT_SOURCE_DIR}/kernel/src/uart.c
        ${CMAKE_CURRENT_SOURCE_DIR}/kernel/src/mem.c
        ${CMAKE_CURRENT_SOURCE_DIR}/fs/ext4/ext4.c
        ${CMAKE_CURRENT_SOURCE_DIR}/fs/ext4/ext4_write.c
        ${CMAKE_CURRENT_SOURCE_DIR}/fs/btrfs/btrfs.c
        ${CMAKE_CURRENT_SOURCE_DIR}/fs/btrfs/btrfs_write.c
)

add_lx_dll(DOSCALLS
        SOURCES ${DOSCALLS_DLL_SOURCES}
        EXPORTS
        DosOpen DosClose DosRead DosWrite DosChgFilePtr
        DosFindFirst DosFindNext DosFindClose
        DosQueryPathInfo DosDelete DosMove DosCreateDir DosDeleteDir
        DosSetCurrentDir DosQueryCurrentDir DosResolvePath DosQueryFSInfoPath DosSetKernelServices DosDisplayPath
        vfs_to_os2_error os2_to_vfs_attrs vfs_to_os2_attrs
        KernThunkStackTo16 KernThunkStackTo32 KernThunkStackTo64
        KernSerialize16BitDD KernUnSerialize16BitDD
        KernCopyIn KernCopyOut
        KernVMAlloc KernVMFree KernVMLock KernVMUnlock
        KernLinToPageList KernVMSetMem KernSelToFlat KernDynamicAPI
        KernRASSysTrace
)

# CMD.EXE and KAYTEVM.EXE embed DOSCALLS.DLL (.incbin, like HELLO.EXE
# above) and load it at startup with kernel/src/lx_dll_loader.c,
# resolving DosOpen, DosRead, ... by name (os2api/os2_api_import.c).
set(DOSCALLS_DLL_PATH ${CMAKE_CURRENT_BINARY_DIR}/DOSCALLS.DLL)
set(DOSCALLS_EMBED_S ${CMAKE_CURRENT_BINARY_DIR}/doscalls_embed.S)
set(DOSCALLS_EMBED_TEMPLATE ${CMAKE_CURRENT_BINARY_DIR}/doscalls_embed.configured.S)
configure_file(${CMAKE_SOURCE_DIR}/os2api/doscalls_embed.S.in ${DOSCALLS_EMBED_TEMPLATE} @ONLY)

# Copied through a custom command so a new DOSCALLS.DLL reassembles it
# (as with lx_test_payload.S above).
add_custom_command(
        OUTPUT ${DOSCALLS_EMBED_S}
        COMMAND ${CMAKE_COMMAND} -E copy ${DOSCALLS_EMBED_TEMPLATE} ${DOSCALLS_EMBED_S}
        DEPENDS ${DOSCALLS_EMBED_TEMPLATE} ${DOSCALLS_DLL_PATH}
        COMMENT "Refreshing doscalls_embed.S (tracks DOSCALLS.DLL)"
)

# CMD.EXE: the console shell's commands (dos_shell_dispatch(), as in
# kernel/src/main.c) as an LX program, built with clang, linked at
# LX_LOAD_BASE and wrapped by makeexe (RUN CMD.EXE).
set(CMD_EXE_SOURCES
        ${CMAKE_CURRENT_SOURCE_DIR}/dos/cmd_main.c
        ${CMAKE_CURRENT_SOURCE_DIR}/dos/dos_commands.c
        ${CMAKE_CURRENT_SOURCE_DIR}/dos/a64.c
        ${CMAKE_CURRENT_SOURCE_DIR}/os2api/os2_api_import.c
        ${CMAKE_CURRENT_SOURCE_DIR}/kernel/src/lx_dll_loader.c
        ${CMAKE_CURRENT_SOURCE_DIR}/kernel/src/string.c
        ${CMAKE_CURRENT_SOURCE_DIR}/kernel/src/kprintf.c
        ${CMAKE_CURRENT_SOURCE_DIR}/kernel/src/kio.c
        ${CMAKE_CURRENT_SOURCE_DIR}/kernel/src/uart.c
        ${DOSCALLS_EMBED_S}
)

set(CMD_EXE_ELF ${CMAKE_CURRENT_BINARY_DIR}/CMD.elf)
set(CMD_EXE_CODE_BIN ${CMAKE_CURRENT_BINARY_DIR}/CMD.code.bin)
set(CMD_EXE_DATA_BIN ${CMAKE_CURRENT_BINARY_DIR}/CMD.data.bin)
set(CMD_EXE_FILE ${CMAKE_CURRENT_BINARY_DIR}/CMD.EXE)

add_custom_command(
        OUTPUT ${CMD_EXE_FILE}
        COMMAND ${CMAKE_C_COMPILER} ${ARCH_FLAGS}
        -fno-stack-protector
        -DOS2_API_USE_IMPORT_TABLE
        -I${CMAKE_CURRENT_SOURCE_DIR}/kernel/include
        -I${CMAKE_CURRENT_SOURCE_DIR}/fs/ext4
        -I${CMAKE_CURRENT_SOURCE_DIR}/fs/btrfs
        -I${CMAKE_CURRENT_SOURCE_DIR}/os2api
        -I${CMAKE_CURRENT_SOURCE_DIR}/dos
        ${LX_LINKER_FLAGS} -T ${LX_APP_LD}
        -o ${CMD_EXE_ELF}
        ${CMD_EXE_SOURCES}
        COMMAND ${CMAKE_OBJCOPY} -O binary --only-section=.text --only-section=.rodata ${CMD_EXE_ELF} ${CMD_EXE_CODE_BIN}
        COMMAND ${CMAKE_OBJCOPY} -O binary --only-section=.data --only-section=.bss ${CMD_EXE_ELF} ${CMD_EXE_DATA_BIN}
        COMMAND bash -c "\"${MAKEEXE}\" \"${CMD_EXE_CODE_BIN}\" \"${CMD_EXE_DATA_BIN}\" \"${CMD_EXE_FILE}\" $(\"${Python3_EXECUTABLE}\" \"${LX_ENTRY_OFFSET_SCRIPT}\" \"${CMD_EXE_ELF}\" main ${LX_LOAD_BASE_HEX} \"${LLVM_NM_EXECUTABLE}\")"
        DEPENDS ${CMD_EXE_SOURCES} ${LX_APP_LD}
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
        COMMENT "Building standalone CMD.EXE (OS/2 LX) from dos/ command set"
        VERBATIM
)
add_custom_target(cmd_exe ALL DEPENDS ${CMD_EXE_FILE})
add_dependencies(cmd_exe lx_host_tools DOSCALLS_lxdll)

# KAYTEVM.EXE: the Kayte bytecode interpreter (kayte/kaytevm_main.c; its
# header has the format), built like CMD.EXE.
set(KAYTEVM_EXE_SOURCES
        ${CMAKE_CURRENT_SOURCE_DIR}/kayte/kaytevm_main.c
        ${CMAKE_CURRENT_SOURCE_DIR}/dos/dos_commands.c
        ${CMAKE_CURRENT_SOURCE_DIR}/dos/a64.c
        ${CMAKE_CURRENT_SOURCE_DIR}/os2api/os2_api_import.c
        ${CMAKE_CURRENT_SOURCE_DIR}/kernel/src/lx_dll_loader.c
        ${CMAKE_CURRENT_SOURCE_DIR}/kernel/src/string.c
        ${CMAKE_CURRENT_SOURCE_DIR}/kernel/src/kprintf.c
        ${CMAKE_CURRENT_SOURCE_DIR}/kernel/src/kio.c
        ${CMAKE_CURRENT_SOURCE_DIR}/kernel/src/uart.c
        ${CMAKE_CURRENT_SOURCE_DIR}/kernel/src/mem.c
        ${DOSCALLS_EMBED_S}
)

set(KAYTEVM_EXE_ELF ${CMAKE_CURRENT_BINARY_DIR}/KAYTEVM.elf)
set(KAYTEVM_EXE_CODE_BIN ${CMAKE_CURRENT_BINARY_DIR}/KAYTEVM.code.bin)
set(KAYTEVM_EXE_DATA_BIN ${CMAKE_CURRENT_BINARY_DIR}/KAYTEVM.data.bin)
set(KAYTEVM_EXE_FILE ${CMAKE_CURRENT_BINARY_DIR}/KAYTEVM.EXE)

add_custom_command(
        OUTPUT ${KAYTEVM_EXE_FILE}
        COMMAND ${CMAKE_C_COMPILER} ${ARCH_FLAGS}
        -fno-stack-protector
        -DOS2_API_USE_IMPORT_TABLE
        -I${CMAKE_CURRENT_SOURCE_DIR}/kernel/include
        -I${CMAKE_CURRENT_SOURCE_DIR}/fs/ext4
        -I${CMAKE_CURRENT_SOURCE_DIR}/fs/btrfs
        -I${CMAKE_CURRENT_SOURCE_DIR}/os2api
        -I${CMAKE_CURRENT_SOURCE_DIR}/dos
        ${LX_LINKER_FLAGS} -T ${LX_APP_LD}
        -o ${KAYTEVM_EXE_ELF}
        ${KAYTEVM_EXE_SOURCES}
        COMMAND ${CMAKE_OBJCOPY} -O binary --only-section=.text --only-section=.rodata ${KAYTEVM_EXE_ELF} ${KAYTEVM_EXE_CODE_BIN}
        COMMAND ${CMAKE_OBJCOPY} -O binary --only-section=.data --only-section=.bss ${KAYTEVM_EXE_ELF} ${KAYTEVM_EXE_DATA_BIN}
        COMMAND bash -c "\"${MAKEEXE}\" \"${KAYTEVM_EXE_CODE_BIN}\" \"${KAYTEVM_EXE_DATA_BIN}\" \"${KAYTEVM_EXE_FILE}\" $(\"${Python3_EXECUTABLE}\" \"${LX_ENTRY_OFFSET_SCRIPT}\" \"${KAYTEVM_EXE_ELF}\" main ${LX_LOAD_BASE_HEX} \"${LLVM_NM_EXECUTABLE}\")"
        DEPENDS ${KAYTEVM_EXE_SOURCES} ${LX_APP_LD}
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
        COMMENT "Building standalone KAYTEVM.EXE (OS/2 LX) - Kayte bytecode interpreter"
        VERBATIM
)
add_custom_target(kaytevm_exe ALL DEPENDS ${KAYTEVM_EXE_FILE})
add_dependencies(kaytevm_exe lx_host_tools DOSCALLS_lxdll)

# BASIC.EXE: the BASIC interpreter (kernel/src/basic.c) as an OS/2 LX
# program, built like CMD.EXE but with no DOSCALLS.DLL - it is pure
# console I/O, and uart.c (the same source the kernel builds) does that
# through the lx_services table at entry: stdin/stdout as a process.
# RUN \BASIC.EXE at the console, `basic` in a Command Prompt window and
# the desktop's BASIC object all run it.
set(BASIC_EXE_SOURCES
        ${CMAKE_CURRENT_SOURCE_DIR}/userland/basic/basic_main.c
        ${CMAKE_CURRENT_SOURCE_DIR}/kernel/src/basic.c
        ${CMAKE_CURRENT_SOURCE_DIR}/kernel/src/uart.c
        ${CMAKE_CURRENT_SOURCE_DIR}/kernel/src/string.c
        ${CMAKE_CURRENT_SOURCE_DIR}/kernel/src/kprintf.c
        ${CMAKE_CURRENT_SOURCE_DIR}/kernel/src/kio.c
)

set(BASIC_EXE_ELF ${CMAKE_CURRENT_BINARY_DIR}/BASIC.elf)
set(BASIC_EXE_CODE_BIN ${CMAKE_CURRENT_BINARY_DIR}/BASIC.code.bin)
set(BASIC_EXE_DATA_BIN ${CMAKE_CURRENT_BINARY_DIR}/BASIC.data.bin)
set(BASIC_EXE_FILE ${CMAKE_CURRENT_BINARY_DIR}/BASIC.EXE)

add_custom_command(
        OUTPUT ${BASIC_EXE_FILE}
        COMMAND ${CMAKE_C_COMPILER} ${ARCH_FLAGS}
        -fno-stack-protector
        -I${CMAKE_CURRENT_SOURCE_DIR}/kernel/include
        ${LX_LINKER_FLAGS} -T ${LX_APP_LD}
        -o ${BASIC_EXE_ELF}
        ${BASIC_EXE_SOURCES}
        COMMAND ${CMAKE_OBJCOPY} -O binary --only-section=.text --only-section=.rodata ${BASIC_EXE_ELF} ${BASIC_EXE_CODE_BIN}
        COMMAND ${CMAKE_OBJCOPY} -O binary --only-section=.data --only-section=.bss ${BASIC_EXE_ELF} ${BASIC_EXE_DATA_BIN}
        COMMAND bash -c "\"${MAKEEXE}\" \"${BASIC_EXE_CODE_BIN}\" \"${BASIC_EXE_DATA_BIN}\" \"${BASIC_EXE_FILE}\" $(\"${Python3_EXECUTABLE}\" \"${LX_ENTRY_OFFSET_SCRIPT}\" \"${BASIC_EXE_ELF}\" main ${LX_LOAD_BASE_HEX} \"${LLVM_NM_EXECUTABLE}\")"
        DEPENDS ${BASIC_EXE_SOURCES} ${LX_APP_LD}
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
        COMMENT "Building standalone BASIC.EXE (OS/2 LX) - the BASIC interpreter"
        VERBATIM
)
add_custom_target(basic_exe ALL DEPENDS ${BASIC_EXE_FILE})
add_dependencies(basic_exe lx_host_tools)

endif()
# End AArch64-only section

# Final kernel image
if(TARGET_ARCH STREQUAL "arm" OR TARGET_ARCH STREQUAL "riscv64")
    # BeagleBone Black / BeagleV-Ahead: a raw image carrying a Linux-style
    # boot header (zImage for bootz, RISC-V Image for booti - see
    # bbb_boot.S / beaglev_boot.S), plus a uEnv.txt that loads and boots it
    # from the SD card's first (FAT) partition.
    add_custom_target(${KERNEL_IMAGE} ALL
            COMMAND ${CMAKE_OBJCOPY} -O binary
            $<TARGET_FILE:os2warp_kernel>
            ${CMAKE_BINARY_DIR}/${KERNEL_IMAGE}
            DEPENDS os2warp_kernel
            COMMENT "Building ${KERNEL_IMAGE} for ${PLATFORM_NAME}"
    )

    add_custom_target(kernel-image DEPENDS ${KERNEL_IMAGE})

    if(TARGET_PLATFORM STREQUAL "QEMU_RISCV")
        install(FILES ${CMAKE_BINARY_DIR}/${KERNEL_IMAGE}
                DESTINATION .
                PERMISSIONS OWNER_READ OWNER_WRITE GROUP_READ WORLD_READ
        )
    else()
        if(TARGET_PLATFORM STREQUAL "BBB")
            set(UENV_TEMPLATE ${CMAKE_SOURCE_DIR}/bootloader/bbb_uEnv.txt.in)
        else()
            set(UENV_TEMPLATE ${CMAKE_SOURCE_DIR}/bootloader/beaglev_ahead_uEnv.txt.in)
        endif()
        configure_file(${UENV_TEMPLATE} ${CMAKE_BINARY_DIR}/uEnv.txt @ONLY)

        install(FILES ${CMAKE_BINARY_DIR}/${KERNEL_IMAGE} ${CMAKE_BINARY_DIR}/uEnv.txt
                DESTINATION .
                PERMISSIONS OWNER_READ OWNER_WRITE GROUP_READ WORLD_READ
        )
    endif()

elseif(TARGET_PLATFORM STREQUAL "RPI3")
    # Raspberry Pi: kernel8.img
    add_custom_target(kernel8.img ALL
            COMMAND ${CMAKE_OBJCOPY} -O binary
            $<TARGET_FILE:os2warp_kernel>
            ${CMAKE_BINARY_DIR}/kernel8.img
            DEPENDS os2warp_kernel
            COMMENT "Building kernel8.img for Raspberry Pi 3+"
    )

    # Alias for consistency
    add_custom_target(kernel-image DEPENDS kernel8.img)

    # Installation
    install(FILES ${CMAKE_BINARY_DIR}/kernel8.img
            DESTINATION .
            PERMISSIONS OWNER_READ OWNER_WRITE GROUP_READ WORLD_READ
    )

else()
    # QEMU: os2warp.img
    add_custom_target(os2warp.img ALL
            COMMAND ${CMAKE_OBJCOPY} -O binary
            $<TARGET_FILE:os2warp_kernel>
            ${CMAKE_BINARY_DIR}/os2warp.img
            DEPENDS os2warp_kernel
            COMMENT "Building os2warp.img for QEMU"
    )

    # Alias for consistency
    add_custom_target(kernel-image DEPENDS os2warp.img)

    # Installation
    install(FILES ${CMAKE_BINARY_DIR}/os2warp.img
            DESTINATION .
            PERMISSIONS OWNER_READ OWNER_WRITE GROUP_READ WORLD_READ
    )
endif()

# QEMU Targets (only for QEMU platform)
if(TARGET_PLATFORM STREQUAL "QEMU")
    find_program(QEMU_EXECUTABLE
            NAMES qemu-system-aarch64
            PATHS
            /usr/bin
            /usr/local/bin
            /opt/homebrew/bin
            /opt/local/bin
    )

    if(NOT QEMU_EXECUTABLE)
        message(WARNING "qemu-system-aarch64 not found: 'make run' and 'make debug' won't work")
    endif()

    execute_process(
            COMMAND uname -m
            OUTPUT_VARIABLE HOST_ARCH
            OUTPUT_STRIP_TRAILING_WHITESPACE
    )

    if(HOST_PLATFORM STREQUAL "macOS")
        if(HOST_ARCH MATCHES "arm64")
            set(QEMU_ACCEL -accel hvf)
            set(QEMU_CPU "max")
        else()
            set(QEMU_ACCEL -accel hvf)
            set(QEMU_CPU "cortex-a72")
        endif()
    elseif(HOST_PLATFORM STREQUAL "Linux")
        set(QEMU_ACCEL -accel kvm)
        set(QEMU_CPU "max")
    else()
        set(QEMU_ACCEL -accel tcg)
        set(QEMU_CPU "cortex-a72")
    endif()

    if(QEMU_EXECUTABLE)
        list(JOIN QEMU_ACCEL " " _accel)
        message(STATUS "QEMU: ${QEMU_EXECUTABLE} -cpu ${QEMU_CPU} ${_accel}")
    endif()

    if(QEMU_EXECUTABLE)
        # Boots the kernel image directly, with the test disk (BOOT + C:,
        # mktestdisk below) as virtio-blk disk0: CONFIG.SYS comes from it.
        add_custom_target(run
                COMMAND ${QEMU_EXECUTABLE}
                -machine virt,gic-version=3
                -cpu ${QEMU_CPU}
                ${QEMU_ACCEL}
                -m 2G
                -smp 4
                -kernel ${CMAKE_BINARY_DIR}/os2warp.img
                -global virtio-mmio.force-legacy=false -drive if=none,id=cdisk,file=${CMAKE_BINARY_DIR}/testdisk.img,format=raw -device virtio-blk-device,drive=cdisk
                -serial mon:stdio
                -display none
                -nographic
                DEPENDS os2warp.img mktestdisk
                COMMENT "Running the kernel in QEMU with the test disk"
        )

        # Same as run, but with EL2 present (virtualization=on), so the
        # kernel's hypervisor (kernel/src/hyp.c) is usable - type VM TEST.
        # Always TCG: HVF can't give a guest EL2 on this machine class, and
        # cortex-a72 keeps EL2 plain ARMv8.0 (no VHE), like the boards.
        add_custom_target(run-vm
                COMMAND ${QEMU_EXECUTABLE}
                -machine virt,gic-version=3,virtualization=on
                -cpu cortex-a72
                -accel tcg
                -m 2G
                -smp 1
                -kernel ${CMAKE_BINARY_DIR}/os2warp.img
                -global virtio-mmio.force-legacy=false -drive if=none,id=cdisk,file=${CMAKE_BINARY_DIR}/testdisk.img,format=raw -device virtio-blk-device,drive=cdisk
                -serial mon:stdio
                -display none
                -nographic
                DEPENDS os2warp.img mktestdisk
                COMMENT "Running the kernel in QEMU with EL2 (type VM TEST)"
        )

        # The in-kernel GUI (type GUI) in a Cocoa window: virtio-gpu or
        # ramfb for the screen, virtio-keyboard and virtio-tablet for input
        # (Cmd+Escape cycles the workplaces). force-legacy=false because
        # virt defaults virtio-mmio to the legacy (v1) transport, which the
        # drivers don't speak.
        add_custom_target(run-gui
                COMMAND ${QEMU_EXECUTABLE}
                -machine virt,gic-version=3
                -cpu ${QEMU_CPU}
                ${QEMU_ACCEL}
                -m 2G
                -smp 4
                -global virtio-mmio.force-legacy=false
                -kernel ${CMAKE_BINARY_DIR}/os2warp.img
                -global virtio-mmio.force-legacy=false -drive if=none,id=cdisk,file=${CMAKE_BINARY_DIR}/testdisk.img,format=raw -device virtio-blk-device,drive=cdisk
                -device virtio-gpu-device
                -device ramfb
                -device virtio-keyboard-device
                -device virtio-tablet-device
                -serial mon:stdio
                -display cocoa
                DEPENDS os2warp.img mktestdisk
                COMMENT "Running the kernel in QEMU with a display (type GUI; Cmd+Escape switches workplaces)"
        )

        # Partition 2 (C:, mounted at /) filesystem for the test disk -
        # BOOT is always FAT16.
        set(TESTDISK_C_FS "btrfs" CACHE STRING "Test disk C: filesystem (btrfs or ext4)")
        set_property(CACHE TESTDISK_C_FS PROPERTY STRINGS btrfs ext4)

        # testdisk.img (scripts/mktestdisk.sh), with CMD.EXE, HELLO.EXE,
        # KAYTEVM.EXE and KAYTE.BC on C:.
        add_custom_target(mktestdisk
                COMMAND ${CMAKE_COMMAND} -E env C_FS=${TESTDISK_C_FS} BUILD_DIR=${CMAKE_BINARY_DIR}
                        ${CMAKE_SOURCE_DIR}/scripts/mktestdisk.sh ${CMAKE_BINARY_DIR}/testdisk.img
                WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
                COMMENT "Building GPT test disk: BOOT (FAT16) + C: (${TESTDISK_C_FS})"
        )
        if(TARGET cmd_exe)
            add_dependencies(mktestdisk cmd_exe)
        endif()
        if(TARGET basic_exe)
            add_dependencies(mktestdisk basic_exe)
        endif()
        if(TARGET HELLO_lxexe)
            add_dependencies(mktestdisk HELLO_lxexe)
        endif()
        if(TARGET kaytevm_exe)
            add_dependencies(mktestdisk kaytevm_exe)
        endif()
        if(TARGET kayte_host_tool)
            add_dependencies(mktestdisk kayte_host_tool)
        endif()

        # Like run, on one CPU.
        add_custom_target(run-testdisk
                COMMAND ${QEMU_EXECUTABLE}
                -machine virt,gic-version=3
                -cpu ${QEMU_CPU}
                ${QEMU_ACCEL}
                -m 2G
                -smp 1
                -kernel ${CMAKE_BINARY_DIR}/os2warp.img
                -global virtio-mmio.force-legacy=false -drive if=none,id=cdisk,file=${CMAKE_BINARY_DIR}/testdisk.img,format=raw -device virtio-blk-device,drive=cdisk
                -serial mon:stdio
                -display none
                -nographic
                DEPENDS os2warp.img mktestdisk
                COMMENT "Running the kernel in QEMU with the test disk, one CPU"
        )

        # Debug with GDB/LLDB
        add_custom_target(debug
                COMMAND ${QEMU_EXECUTABLE}
                -machine virt,gic-version=3
                -cpu ${QEMU_CPU}
                ${QEMU_ACCEL}
                -m 2G
                -kernel ${CMAKE_BINARY_DIR}/os2warp.img
                -serial stdio
                -monitor none
                -nographic
                -s -S
                DEPENDS os2warp.img
                COMMENT "Debug mode - waiting for GDB/LLDB on :1234"
        )
    endif()

    # ISO Building (QEMU only)
    find_program(XORRISO_EXECUTABLE
            NAMES xorriso
            PATHS /usr/bin /usr/local/bin /opt/homebrew/bin
    )

    if(XORRISO_EXECUTABLE)
        set(ISO_OUTPUT ${CMAKE_BINARY_DIR}/os2warp-arm64.iso)

        # Copy build script to build directory if it exists
        if(EXISTS ${CMAKE_SOURCE_DIR}/scripts/build_iso.sh)
            configure_file(
                    ${CMAKE_SOURCE_DIR}/scripts/build_iso.sh
                    ${CMAKE_BINARY_DIR}/build_iso.sh
                    COPYONLY
            )

            add_custom_target(iso
                    COMMAND chmod +x ${CMAKE_BINARY_DIR}/build_iso.sh
                    COMMAND ${CMAKE_BINARY_DIR}/build_iso.sh ${CMAKE_BINARY_DIR}
                    DEPENDS os2warp.img
                    WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
                    COMMENT "Building an ISO holding the kernel image"
            )

            message(STATUS "ISO building enabled: 'make iso' will create ${ISO_OUTPUT}")
        endif()
    else()
        message(STATUS "ISO building disabled - install xorriso: brew install xorriso")
    endif()

endif() # End QEMU-only section

# QEMU RISC-V Targets (only for QEMU_RISCV platform)
if(TARGET_PLATFORM STREQUAL "QEMU_RISCV")
    find_program(QEMU_RISCV_EXECUTABLE
            NAMES qemu-system-riscv64
            PATHS /usr/bin /usr/local/bin /opt/homebrew/bin /opt/local/bin
    )
    if(NOT QEMU_RISCV_EXECUTABLE)
        message(WARNING "qemu-system-riscv64 not found - 'make run' will not work")
        if(HOST_PLATFORM STREQUAL "macOS")
            message(STATUS "Install with: brew install qemu")
        else()
            message(STATUS "Install with: sudo apt install qemu-system-misc (Ubuntu/Debian)")
        endif()
    endif()

    # A small MBR test card (scripts/mksdcard.py): a FAT32 boot partition
    # (C:) with CONFIG.SYS, README.TXT and a subdirectory, plus an ext4
    # partition when mke2fs is available. Only built when missing, so files
    # the kernel writes to it survive between runs (delete it to reset).
    set(SDCARD_IMAGE ${CMAKE_BINARY_DIR}/sdcard.img)
    find_program(MKE2FS_EXECUTABLE
            NAMES mke2fs mkfs.ext4
            PATHS /opt/homebrew/opt/e2fsprogs/sbin /usr/local/opt/e2fsprogs/sbin /sbin /usr/sbin
    )
    if(MKE2FS_EXECUTABLE)
        set(MKSDCARD_EXT4_ARGS --mke2fs ${MKE2FS_EXECUTABLE})
    else()
        set(MKSDCARD_EXT4_ARGS "")
        message(STATUS "mke2fs not found - the QEMU_RISCV test SD card gets a FAT32 partition only")
    endif()
    add_custom_command(
            OUTPUT ${SDCARD_IMAGE}
            COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/scripts/mksdcard.py
                    ${MKSDCARD_EXT4_ARGS} ${SDCARD_IMAGE}
            DEPENDS ${CMAKE_SOURCE_DIR}/scripts/mksdcard.py
            WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
            COMMENT "Building QEMU RISC-V test SD card (sdcard.img)"
    )
    add_custom_target(mksdcard DEPENDS ${SDCARD_IMAGE})

    if(QEMU_RISCV_EXECUTABLE)
        set(QEMU_RISCV_ARGS
                -machine virt
                -smp 4
                -m 512M
                -bios default
                -kernel ${CMAKE_BINARY_DIR}/${KERNEL_IMAGE}
                -device sdhci-pci
                -nographic
                -serial mon:stdio
        )
        set(QEMU_RISCV_SD_ARGS
                -drive if=none,id=sd0,file=${SDCARD_IMAGE},format=raw
                -device sd-card,drive=sd0
        )

        # Boot with the test SD card - DIR/TYPE/CD then work on real files.
        # Ctrl-A X quits QEMU.
        add_custom_target(run
                COMMAND ${QEMU_RISCV_EXECUTABLE} ${QEMU_RISCV_ARGS} ${QEMU_RISCV_SD_ARGS}
                DEPENDS ${KERNEL_IMAGE} ${SDCARD_IMAGE}
                USES_TERMINAL
                COMMENT "Running OS/2 kernel in QEMU riscv64 virt with the test SD card (Ctrl-A X quits)"
        )

        # Same, with an empty SD slot.
        add_custom_target(run-nocard
                COMMAND ${QEMU_RISCV_EXECUTABLE} ${QEMU_RISCV_ARGS}
                DEPENDS ${KERNEL_IMAGE}
                USES_TERMINAL
                COMMENT "Running OS/2 kernel in QEMU riscv64 virt without an SD card"
        )

        # Paused at reset, waiting for GDB/LLDB on :1234, e.g.
        #   lldb build-qemu-riscv/kernel/os2warp_kernel -o 'gdb-remote 1234'
        add_custom_target(debug
                COMMAND ${QEMU_RISCV_EXECUTABLE} ${QEMU_RISCV_ARGS} ${QEMU_RISCV_SD_ARGS} -s -S
                DEPENDS ${KERNEL_IMAGE} ${SDCARD_IMAGE}
                USES_TERMINAL
                COMMENT "Debug mode - waiting for GDB/LLDB on :1234"
        )
    endif()
endif()

if(TARGET_PLATFORM STREQUAL "RPI3")
    if(EXISTS ${CMAKE_SOURCE_DIR}/scripts/create_sdcard.sh)
        configure_file(
                ${CMAKE_SOURCE_DIR}/scripts/create_sdcard.sh
                ${CMAKE_BINARY_DIR}/create_sdcard.sh
                COPYONLY
        )

        add_custom_target(sdcard
                COMMAND chmod +x ${CMAKE_BINARY_DIR}/create_sdcard.sh
                COMMAND ${CMAKE_BINARY_DIR}/create_sdcard.sh ${CMAKE_BINARY_DIR} ${CMAKE_SOURCE_DIR}
                DEPENDS kernel8.img
                WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
                COMMENT "Building the Raspberry Pi 3+ SD card image (os2warp-rpi3.img)"
        )
    endif()
endif()
