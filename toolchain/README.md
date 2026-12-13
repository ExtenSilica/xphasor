# toolchain/

This package declares its toolchain as **external** (`toolchain.external: true`).
Install `riscv64-unknown-elf-gcc` (or whatever your target uses) on the host
that runs `xsil run` / `xsil test`.

If/when you bundle a toolchain inside the package, set `toolchain.external` to
`false` in `manifest.json` and unpack the toolchain into this directory.
