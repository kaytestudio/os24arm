# Kayte

Kayte is a small scripting language, an early proof of concept. Upstream it
lives at [ringsce/kayte-lang](https://github.com/ringsce/kayte-lang); this
is the copy os24arm builds against.

Two pieces are used here:

- **`kayte`, the host tool** (`kayte.lpr` and the `.pas` units), a Free
  Pascal program that runs on the build machine. `kayte/CMakeLists.txt`
  builds it when `fpc` is found. `kayte --compile file.kayte -o
  file.bytecode` compiles a script; `--help` lists the other options.
- **`KAYTEVM.EXE`** (`kaytevm_main.c`), a bytecode interpreter built as an
  OS/2 LX program for this system (the top-level `CMakeLists.txt`). The LX
  loader passes a program no arguments, so it always runs `KAYTE.BC` from
  the current directory, or else from the root. `scripts/mktestdisk.sh`
  compiles `examples/hello.kayte` onto the C: test disk as `KAYTE.BC`;
  `RUN KAYTEVM.EXE` runs it.

The bytecode layout is the one `cli.pas` writes, and the opcodes are
`bytecodetypes.pas`'s; the header of `kaytevm_main.c` has the details.

What the language handles today is what `examples/hello.kayte` shows:
`print`, `let`, integer arithmetic, string concatenation with `&` and
comparisons:

```
print "Hello from Kayte, running inside OS/2 Warp ARM64!"
let x = 2 + 3 * 4
print x
let s = "Ka" & "yte"
print s
```

The os24arm build doesn't use the rest of this directory: the Lazarus
form files and the ARM64 Mach-O, ELF and PE emitters (`kayte_arm64_*.c`,
`kaytearm64*.pas`).

License: GPLv3, see `LICENSE`.
