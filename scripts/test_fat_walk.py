#!/usr/bin/env python3
"""Verify what a fat_harness run left in a fixture image.

Parses the FAT directly (FAT16 or FAT32 - the variant decides where the
root directory lives and how wide the FAT entries are, per the Microsoft
spec, exactly as fat32.c decides it from the cluster count) and asserts
the state the harness's COPY/REN/DEL/MD/RD sequence must leave behind:
CONFIG.SYS untouched, MOVED.SYS carrying its content, and COPY1.SYS,
COPY2.SYS and WORK gone. This is the independent oracle - it does not
share a line of code with the driver it judges.

Usage: test_fat_walk.py <image> <fat16|fat32> <expected-config-file>
"""
import struct
import sys

EOC16, EOC32 = 0xFFF8, 0x0FFFFFF8


def walk(img, variant):
    bps = struct.unpack_from('<H', img, 11)[0]
    spc = img[13]
    rsv = struct.unpack_from('<H', img, 14)[0]
    nfats = img[16]
    fat_off = rsv * bps
    if variant == 'fat32':
        fat_sz = struct.unpack_from('<I', img, 36)[0]
        root_clus = struct.unpack_from('<I', img, 44)[0]
        root_region = None
    else:
        fat_sz = struct.unpack_from('<H', img, 22)[0]
        root_entries = struct.unpack_from('<H', img, 17)[0]
        root_off = (rsv + nfats * fat_sz) * bps
        root_region = img[root_off:root_off + root_entries * 32]
        root_clus = None
    data_off = (rsv + nfats * fat_sz) * bps + (
        0 if variant == 'fat32' else root_entries * 32)

    def chain(clus):
        out = []
        while True:
            out.append(clus)
            if variant == 'fat32':
                nxt = struct.unpack_from('<I', img, fat_off + clus * 4)[0] & 0x0FFFFFFF
                if nxt >= EOC32:
                    return out
            else:
                nxt = struct.unpack_from('<H', img, fat_off + clus * 2)[0]
                if nxt >= EOC16:
                    return out
            clus = nxt

    def data(first):
        return b''.join(
            img[data_off + (c - 2) * spc * bps:data_off + (c - 1) * spc * bps]
            for c in chain(first))

    def parse(raw):
        files, dirs = {}, []
        for i in range(0, len(raw), 32):
            e = raw[i:i + 32]
            if len(e) < 32 or e[0] == 0x00:
                break
            if e[0] == 0xE5 or (e[11] & 0x08) or (e[11] & 0x0F) == 0x0F:
                continue
            name = (e[0:8].decode(errors='replace').rstrip() + '.' +
                    e[8:11].decode(errors='replace').rstrip()).rstrip('.').upper()
            clus = (struct.unpack_from('<H', e, 20)[0] << 16) | struct.unpack_from('<H', e, 26)[0]
            size = struct.unpack_from('<I', e, 28)[0]
            if e[11] & 0x10:
                dirs.append((name, clus))
            else:
                files[name] = data(clus)[:size]
        return files, dirs

    def dir_raw(clus):
        if clus is None:
            return root_region
        return data(clus)

    if variant == 'fat32':
        files, dirs = parse(dir_raw(root_clus))
    else:
        files, dirs = parse(dir_raw(None))
    for name, clus in dirs:
        sub, subdirs = parse(dir_raw(clus))
        for k, v in sub.items():
            files[name + '/' + k] = v
        for sname, sclus in subdirs:
            sub2, _ = parse(dir_raw(sclus))
            for k, v in sub2.items():
                files[name + '/' + sname + '/' + k] = v
    return files


def main():
    img = open(sys.argv[1], 'rb').read()
    variant = sys.argv[2]
    expected = open(sys.argv[3], 'rb').read()
    files = walk(img, variant)

    problems = []
    if files.get('CONFIG.SYS') != expected:
        problems.append('CONFIG.SYS is missing or its content changed')
    if files.get('MOVED.SYS') != expected:
        problems.append('MOVED.SYS (the REN target) is missing or differs')
    for gone in ('COPY1.SYS', 'COPY2.SYS', 'WORK', 'WORK/INSIDE.TXT'):
        if gone in files:
            problems.append('%s still exists (the DEL/RD never landed)' % gone)

    if problems:
        for p in problems:
            print('WALK FAIL: ' + p)
        print('files seen: ' + ', '.join(sorted(files)))
        sys.exit(1)
    print('%s walk: CONFIG.SYS intact, MOVED.SYS carries the content, '
          'deletions landed (%d files seen)' % (variant, len(files)))


if __name__ == '__main__':
    main()
