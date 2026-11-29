# The HiDPI display driver

`drivers/display` is the kernel graphics subsystem's display side:
framebuffer discovery, display identification, HiDPI scaling and
damage-tracked software blitting, in freestanding C11 with no heap.
Every module is independent, so a board can bring them up in order and
use only what it has.

## Modules

| Module | Files | Responsibility |
|---|---|---|
| HiDPI metrics | `hidpi_display.h/.c` | DPI from pixels and panel mm; integer and 0.25-snapped fractional scale factors; logical (scale-1) screen size |
| Firmware handoff | `gop_hook.h/.c`, `simplefb.h/.c` | A UEFI boot stub's GOP mode, or a device tree `simple-framebuffer` node |
| EDID and DDC | `edid.h/.c`, `ddc_gpio.c` | 128-byte EDID blocks over open-drain GPIO I2C (0x50, E-DDC segment register 0x30), checksum validation, base DTD and CTA-861 parsing |
| AArch64 MMU | `arm64_fb_mmu.h` | MAIR attributes and 4 KB page-table entries for the framebuffer, plus the TLB invalidate |
| Blitter and damage | `fb_blit.h/.c`, `fb_damage.h/.c`, `fb_glyph.h/.c` | Clipped XRGB8888/XBGR8888/RGB565 fills and copies, scaled 1-bit glyphs, dirty bounding boxes |

The kernel links the whole set as the `hidpi_display` library
(`kernel/CMakeLists.txt`). The in-kernel GUI draws in logical
(scale-1) coordinates: `fb_putpixel`, `fb_fillrect` and `fb_drawstring`
(`kernel/src/gui/framebuffer.c`) are the one seam where logical turns
into physical, through the driver's blitter and glyph renderer - the
compositor's surfaces, cursor and decorations all go through them, so
everything scales together. The scale comes from the computed metrics at
`fb_init`: the panel's size is the real EDID when the display has one
(virtio-gpu's GET_EDID, `kernel/src/gui/virtio_gpu.c`, checksummed
through `edid_parse_base`), else the 96 DPI fallback, which QEMU's
virtio-gpu and ramfb land on (scale 1). `GUI <n>` (1-8) pins the scale
for the desktop command. `fb_get_width_logical`/`fb_get_height_logical`
give the screen size in those logical coordinates. The present is
damage-tracked too: every primitive records the physical rectangle it
touched (`fb_note_damage`), and `fb_present` (drivers/video/virtiofb.c)
copies just the merged bounds to the front buffer and syncs that
rectangle with virtio-gpu - a pointer move costs a cursor-sized copy,
not a whole-screen one.

## Scaling

96 DPI is the baseline (1 inch = 25.4 mm). `hidpi_metrics_for_display`
is the usual entry point: pixel size in, EDID base block (or NULL)
alongside, metrics and the size's provenance out. A panel whose EDID gives an
exact mm size gets its DPI from that; a mode with no size (QEMU's
virtio-gpu and ramfb) gets `hidpi_96dpi_fallback()` and lands on a
scale of exactly 1. The fractional scale snaps to 0.25 steps, and
rectangle edges round at both ends (`blit_logical_to_px`), so adjacent
logical panels at 1.25x or 1.5x share their boundary pixel: no 1-pixel
gaps, no overlaps. The GUI's own scale is the metrics' integer one
(glyph cells must scale whole); fractional scales still drive the
rect math, and are what a real panel would get.

## Firmware handoff

Both paths end in the same `display_mode_t`, and the kernel's entry
code has to keep what the stub passes: `boot.S` parks x0 (the DTB's
physical address, from QEMU's -kernel and a UEFI stub alike) into
`boot_dtb_addr` before dropping to EL1. The symbol is defined in C
(`kernel/src/boot_args.c`) and pinned to `.data` with a section
attribute - `el1_entry` clears BSS after the store, and a plain C
definition lands in `.bss`, which is how the pointer got wiped before
anyone read it (the fwfb smoke boot caught that). `fb_init` walks the
tree with `simplefb_from_fdt`; when the format is one the GUI can draw
(XRGB8888), `fb_init_driver` adopts the stub's buffer: the GUI draws
straight into it and no device is programmed - the stub's scanout
shows what we paint. Adoption is guarded by stride sanity, capacity,
and reachability (identity-mapped RAM only: the user window at
0x60000000 is unmapped in the kernel's own tables, and a buffer there
faulted on the first draw). `fb_adopted()` says the display is the
firmware's; `desktop_at_boot` and DESKTOP count it as one, so a
handoff boot lands in the Workplace Shell like a virtio boot. Without
a node - or with an unusable one - virtio-gpu/ramfb run as before.
Reproduce it: `scripts/mk-fwfb-dtb.sh` patches the node into QEMU's
own DTB, `scripts/run-vm.sh --fwfb` boots with it interactively, and
the boot smoke's `fwfb` / `fwfb-nogpu` modes assert both shapes (with
and without a virtio-gpu attached) in CI. A third, already running
path: virtio-gpu's `VIRTIO_GPU_CMD_GET_EDID` (`virtio_gpu_get_edid`),
negotiated as `VIRTIO_GPU_F_EDID`, feeds the display's EDID straight
into the metrics at `fb_init`.

## MAIR and the framebuffer mapping

`kernel/src/mmu.c` programs MAIR_EL1 with three attributes:

| Index | Encoding | Use |
|---|---|---|
| 0 | 0x00 Device-nGnRnE | MMIO |
| 1 | 0x44 Normal Non-Cacheable | the framebuffer: store buffers combine burst pixel writes, nothing pollutes the data caches |
| 2 | 0xFF Normal WB | everything else |

Mapping the framebuffer as Device-nGnRnE instead stalls burst writes and
alignment-faults on unaligned rows. `arm64_fb_mmu.h` builds 4 KB page
descriptors against index 1 (`fb_make_4kb_pte`) and invalidates the TLB
range after them (`arm64_flush_fb_tlb`, with dsb ishst before and
dsb ish + isb after; the fb mappings are global, so a VA-only
invalidate finds them).

## DDC over GPIO

The bit-banged master in `ddc_gpio.c` knows the protocol, not the pins:
a board fills a `ddc_gpio_ops_t` (drive low / release per line, read
SDA, optional SCL read for clock stretching, a half-bit delay of about
5 us). Lines are only ever driven low or released, so the pull-ups
assert the high level and a monitor holding a line low is never fought.
Blocks 0 and 1 are plain reads at 0x50; blocks from index 2 on write the
256-byte segment number to the E-DDC segment register at 0x30 first.
With no DDC lines at all, callers just skip to the 96 DPI fallback.

## Testing

`scripts/test_display_driver.sh` compiles the driver with the host
compiler and runs `drivers/display/tests/host_harness.c`: metric math
and the fallback, EDID base/CTA-861 parsing, the bit-bang against a
simulated open-drain bus (including the segment-register path),
GOP and device-tree handoffs, blitter clipping and packing, the
fractional-scale seam check, damage tracking and glyphs.

Manual, needs the running kernel (the bring-up checklist's hardware
half): map a framebuffer with MAIR index 1, run dsb ish + isb, and fill
32-bit and 16-bit rows without an ESR_EL1 alignment fault.
