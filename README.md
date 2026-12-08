# sixel-screen

Present an existing CPU framebuffer on a SIXEL or SIXEL+ terminal through a
small C API. The application chooses its output; opening a session negotiates
the available protocol features.

Start with the [developer adoption guide](docs/adopting.md) for requirements,
tested installation and link commands, first pixels, events and the API index.
The [framebuffer example](examples/framebuffer.c) is the complete runnable
integration. [Receiver interoperability](tests/INTEROPERABILITY.md) records
independent replay and live receiver observations.

## Binary releases

Each release provides a development package and the framebuffer example for
Linux x86_64 (glibc), macOS arm64, and Windows x64 under Cygwin. Windows users
need the Cygwin runtime and zlib. The musl packages for x86_64, AArch64,
hard-float ARM and RISC-V 64 contain static archives and a fully static example.
Verify the downloaded archive against the release's `SHA256SUMS.txt`.

CI runs the Linux PTY, downstream installation and independent receiver tests.
The other builds run the portable version and frame-contract tests and execute
the installed example's checksum mode. Cross builds execute through QEMU.
Release runs on main start at v0.1.0, calculate subsequent versions from
conventional commits and publish after all seven packages pass.
