# Other boards

## Raspberry Pi 3 / 3+

```bash
cmake -B build-rpi -DTARGET_PLATFORM=RPI3 \
      -DCMAKE_C_COMPILER=$(brew --prefix llvm)/bin/clang -DCMAKE_ASM_COMPILER=$(brew --prefix llvm)/bin/clang
cmake --build build-rpi        # build-rpi/kernel8.img
```

`cmake --build build-rpi --target sdcard` packs `build-rpi/os2warp-rpi3.img`:
a 128 MB flashable image with a FAT32 boot partition (the Pi firmware
`bootcode.bin`, `start.elf`, `fixup.dat` - fetched from the
raspberrypi/firmware repo into `$RPI_FIRMWARE` or `/tmp/rpi-firmware` -
plus `config.txt` and `kernel8.img`) and an ext4 hard-disk partition.
Flash it with the Raspberry Pi Imager, Etcher or
`dd if=build-rpi/os2warp-rpi3.img of=/dev/sdX bs=4M`.
The loose files stay in `build-rpi/sdcard_files` for copying to a FAT32
card by hand. The console is the PL011 UART at 115200 baud:
GND on pin 6, the cable's RX on pin 8 (TX), its TX on pin 10 (RX).

The Pi kernel is small but not just a prompt: its entry code
(`kernel/src/rpi_boot.S`) drops from EL2/EL3 to EL1 and parks the other
cores; `rpi_main.c` is a serial shell with VER, HELP, MEM, ECHO, CD,
DIR, TYPE and EXIT; sdhci.c's generic backend drives the card slot (the
Arasan EMMC at 0x3F300000 - a standard SDHCI, and where the card is
attached by default, in QEMU's raspi3b and on real hardware) and the
boot FAT partition mounts as C:, the ext4 partition as `\mmc0p2`. No
MMU, user mode or desktop - and kernel8.img carries only what the shell
calls, a few tens of KB instead of the aarch64 stack the QEMU kernel
links.
QEMU runs it, with the packed image as its card (the CI job boots it
exactly like this):

```bash
qemu-system-aarch64 -M raspi3b -kernel build-rpi/kernel8.img \
    -sd build-rpi/os2warp-rpi3.img -serial stdio -display none
```

## BeagleBone Black, BeagleV-Ahead, QEMU RISC-V

```bash
cmake -B build-bbb -DTARGET_PLATFORM=BBB -DCMAKE_C_COMPILER=... -DCMAKE_ASM_COMPILER=...
cmake --build build-bbb                     # or: ci/scripts/build-beagle.sh BBB

cmake -B build-qemu-riscv -DTARGET_PLATFORM=QEMU_RISCV -DCMAKE_C_COMPILER=... -DCMAKE_ASM_COMPILER=...
cmake --build build-qemu-riscv --target run # Ctrl-A X quits
```

These ports build a smaller kernel:

- boot code: `bbb_boot.S` or `beaglev_boot.S`;
- a 16550 UART driver;
- a serial prompt: VER, HELP, MEM, ECHO, CLS, EXIT, plus CD, DIR and TYPE
  through the OS/2 API;
- a microSD driver (`sdhci.c`: the AM335x MMCHS, the TH1520's DWC MSHC,
  QEMU's `sdhci-pci`), MBR/GPT probing, FAT16/32 and ext4.

The boot FAT partition becomes C:, other volumes `\<partition>`.

| | BeagleBone Black | BeagleV-Ahead | QEMU RISC-V |
|---|---|---|---|
| CPU | Cortex-A8 (ARMv7, 32-bit) | 4x XuanTie C910 (RV64GC) | RV64GC, 4 harts |
| Boot | U-Boot `bootz` at 0x82000000 | U-Boot `booti` at 0x200000 | OpenSBI, `-kernel` at 0x80200000 |
| Console | UART0, J1 header (3.3 V, 115200) | UART0 debug header | ns16550a |
| Card | `mmc 0:1` (hold S2 at power-on) | `mmc 1:1` | `scripts/mksdcard.py`: FAT32 + ext4 |

For a board, copy the image and the generated `uEnv.txt` to the card's
FAT partition. To boot by hand from U-Boot:

```
load mmc 0:1 0x82000000 os2warp-bbb.img; bootz 0x82000000 - ${fdtcontroladdr}
load mmc 1:1 0x200000 os2warp-beaglev-ahead.img; booti 0x200000 - ${fdtcontroladdr}
```

Neither board is emulated by QEMU, and neither image has been run on real
hardware yet. The same boot code and drivers were smoke-tested in QEMU
with only the device addresses changed (`ast2600-evb` for ARMv7,
`riscv64 virt` for RV64). These ports have no MMU, interrupts, GUI or LX
loader. LX programs contain AArch64 code, so they couldn't run on these
CPUs anyway.
