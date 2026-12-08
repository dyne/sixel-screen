# sixel-screen

Present an existing CPU framebuffer on a SIXEL or SIXEL+ terminal through a
small C API. The application chooses its output; opening a session negotiates
the available protocol features.

Visit the [developer website](https://dyne.org/sixel-screen/) for the interactive framebuffer and the [agent index](https://dyne.org/sixel-screen/llms.txt) for plain-text guides and source.

Start with the [developer adoption guide](docs/adopting.md) for requirements,
tested installation and link commands, first pixels, events and the API index.
The [framebuffer example](examples/framebuffer.c) is the complete runnable
integration. [Receiver interoperability](tests/INTEROPERABILITY.md) records
independent replay and live receiver observations.

## Binary releases

Each binary archive extracts into one directory and includes the README, MIT
license, public headers, documentation and framebuffer example source. The
`VERSION` file in that directory gives the release number.

- `sixel-screen_linux-portable.tar.gz` contains five install prefixes. Use `linux-x86_64/`
  for glibc or one of `linux-musl-x86_64/`, `linux-musl-arm_64/`,
  `linux-musl-arm_hf/` and `linux-musl-riscv_64/` for a static build. Each
  target has its own `bin/`, `include/`, `lib/` and dependency licenses.
- `sixel-screen_macos-arm64.tar.gz` contains the macOS ARM64 build.
- `sixel-screen_windows-cygwin-x86_64.tar.gz` contains the Windows x64
  build and requires the Cygwin runtime and zlib.

Verify your download against `SHA256SUMS.txt` before extracting it. CI runs
the Linux PTY, downstream installation and independent receiver tests. The
other builds run the portable version and frame-contract tests. All seven
builds execute the packaged example’s checksum mode before release.

## Licensing

sixel-screen is distributed under the [MIT License](LICENSE).

Copyright (c) 2026 Dyne.org foundation

Designed, written and maintained by Denis Roio <jaromil@dyne.org>
