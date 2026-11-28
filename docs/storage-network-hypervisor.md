# Storage, networking and the hypervisor

## File systems and storage

```
shell commands, os2api (DosOpen, DosFindFirst, DosResolvePath, ...), Linux calls
        │
kernel/src/vfs.c  (mounts, open files, path dispatch, drive letters)
        │
   HPFS · FAT16/32 · ext4 · btrfs · f2fs · ramfs (/tmp)
        │
blkdev (GPT, MBR)  ←  virtio-blk  ·  USB mass storage (xHCI)  ·  SD (boards)
```

| driver | where | reads | writes |
|---|---|---|---|
| HPFS (`fs/hpfs`) | the USB stick, D: | yes | yes: files (extents in the fnode or anodes) and directories; clean/dirty marking, and a full check (`AUTOCHECK`, `CHKDSK`) before a dirty volume is mounted read-write |
| FAT16/FAT32 (`kernel/src/fat32.c`) | `MOUNT`ed volumes, the BOOT partition, SD cards | yes | create, write, mkdir, delete, rename |
| ext4 (`fs/ext4`) | C: on the test disk, or `MOUNT`ed | yes | create, write, truncate, delete, mkdir, rmdir, rename (not with `metadata_csum`/`uninit_bg`: read-only then); checked against `e2fsck` by `scripts/test_ext4_driver.sh` |
| btrfs (`fs/btrfs`) | C: on the test disk (`C_FS=btrfs`) | yes | copy-on-write with checksummed nodes, but no extent or checksum tree: written volumes are for this system only |
| f2fs (`fs/f2fs`) | C: if it's f2fs, or `MOUNT`ed | yes | create, write, truncate, delete, mkdir, rmdir, rename; superseded blocks freed, and a segment cleaner (owners from the segment summaries) when free segments run low; self-checked only (`scripts/test_f2fs_driver.sh`, whose `--format` makes an empty volume) |
| ramfs (`kernel/src/ramfs.c`) | `/tmp` | | |

The stick (`userland/make-stick.sh`, built by `scripts/mkhpfs.py`) holds
the desktop and its programs in a hidden `\OS2` folder, and is UNIXROOT
(`SET UNIXROOT=D:` in `CONFIG.SYS`). Linux programs see its `/usr`,
`/etc`, `/bin` and `/var`, so installed packages stay there.

`MOUNT device \dir` takes any of these (by their superblocks), and
virtio disks after the first are `disk1`, `disk2`, ... (their MBR
partitions `disk1p1`, ...), for volumes to try out:
`-drive if=none,id=x,file=vol.img,format=raw -device virtio-blk-device,drive=x`.

C: in QEMU is a GPT disk image (`scripts/mktestdisk.sh`: a FAT16 BOOT
partition and an ext4 or btrfs C: partition), given to the kernel as a
virtio-blk disk (`kernel/src/blkdev.c`, polled, on virtio-mmio): what the
system writes to C: is kept in `build/testdisk.img`. (Without one, the
kernel falls back to a 24 MB RAM window QEMU can preload.)

## Networking

A virtio-net driver (`kernel/src/net/virtio_net.c`) and lwIP 2.2.0
(`external/lwip`) give the kernel the network. IPv4 has DHCP, DNS, ICMP,
UDP and TCP. IPv6 has link-local and SLAAC addresses. The interface is
`lan0`.

- The shell: `PING`, `IFCONFIG` and `HOST`.
- Linux programs: TCP, UDP and raw ICMP sockets, dual-stack IPv6,
  loopback, poll/epoll. The name servers come from DHCP when there's no
  `/etc/resolv.conf`.

So busybox's `wget` (also HTTPS, without certificate checks), `nc`,
`nslookup` and `ping6` work, and so does WebExplorer.

```
sh -c "wget -qO- http://example.com/ | head"
rpm -i make                   # from the host's repository: userland/serve-rpms.sh
```

## The hypervisor

When QEMU gives the kernel EL2 (`scripts/run-vm.sh` without `--hvf`:
`virtualization=on`, emulated), `kernel/src/hyp.c` is a small type-2
hypervisor:

- stage-2 page tables;
- a vCPU run loop that turns traps into MMIO exits;
- a virtual GIC (`vgic.c`) and an emulated PL011 (`vm_pl011.c`).

`VM TEST` boots a built-in hello guest (`vm_guest_hello.S`) and connects
the console to it. Ctrl+] gets back to the host. `scripts/run-vm.sh
--test` runs `VM TEST` non-interactively and checks its output.
