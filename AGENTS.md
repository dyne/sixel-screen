# Working with sixel-screen

## Use the library in an application

Start with the [framebuffer example](examples/framebuffer.c). It sends the same
CPU-readable RGB24 pixels to a terminal or a checksum presenter. The
[adoption guide](docs/adopting.md) has tested commands for compiling an
external consumer with `pkg-config`, including shared and static linkage.
Use the [public header](include/sixel-screen.h) for ownership, timeouts and
return values, and the [API index](docs/api.md) to find a call or event.

1. Open a session with input and output on the same interactive terminal.
   Request a PTY when running over SSH.
2. Pass the full RGB24 frame to `sixel_screen_present()`. Stride is measured
   in bytes. Keep the pixels readable until the call returns.
3. Call `sixel_screen_poll_event()` even when the image is static. Polling
   services pending output and receiver feedback as well as keyboard input.
4. Call `sixel_screen_close()` on every exit path after a successful open so
   the library can restore terminal modes.

For a release download, read `VERSION` in the archive root. On Linux, enter
the target directory for your architecture and libc. From the install prefix,
run `./bin/framebuffer checksum` (on Cygwin, `./bin/framebuffer.exe checksum`).
It should print `checksum 3b923f904405dec5` without a terminal. To exercise
actual presentation, use `terminal` in a SIXEL-capable terminal and press
`q` or Escape to exit.

## Change and test the library

The build requires a C99 compiler, CMake, pkg-config, and the libsixel and
zlib development files. The Linux tests also use Python 3, PTYs, `readelf`
and `nm`. Run these commands from the repository root.

```sh
cmake -S . -B build -DBUILD_TESTING=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

On Linux, `negotiation` and `tty_lifecycle` exercise terminal behavior on
PTYs. `docs_consumer` builds and runs the example using the commands printed
in the adoption guide. For independent receiver replay, configure with
`-DSIXEL_SCREEN_RECEIVER_SOURCE=/absolute/path/to/sixel-desktop`; CTest
skips that test when the receiver checkout is absent. See the
[receiver interoperability report](tests/INTEROPERABILITY.md).
