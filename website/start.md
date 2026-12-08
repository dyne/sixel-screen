# Run the framebuffer example

The release includes a small C program that draws a 32 × 24 pixel pattern. Run its checksum mode first to check the installation. Then send the same pixels to a terminal.

## Choose a release

Download the archive for your platform and the accompanying `SHA256SUMS.txt` from the [release page](https://github.com/dyne/sixel-screen/releases/latest). Each archive contains headers, libraries, example source and the offline guides. The `VERSION` file in the archive root identifies the build.

| Platform | Archive | Install prefix inside the extracted directory |
| --- | --- | --- |
| Linux x86_64 with glibc | `sixel-screen_linux-portable.tar.gz` | `linux-x86_64/` |
| Linux with musl | Same Linux archive | `linux-musl-x86_64/`, `linux-musl-arm_64/`, `linux-musl-arm_hf/` or `linux-musl-riscv_64/` |
| macOS on Apple silicon | `sixel-screen_macos-arm64.tar.gz` | Archive root |
| Windows x64 with Cygwin | `sixel-screen_windows-cygwin-x86_64.tar.gz` | Archive root. Install the Cygwin runtime and zlib. |

For example, on a glibc-based x86_64 Linux system, verify the downloaded archive before extracting it. Run the following in the directory containing both files.

```sh
grep ' sixel-screen_linux-portable.tar.gz$' SHA256SUMS.txt | sha256sum --check &&
  tar -xzf sixel-screen_linux-portable.tar.gz
cd sixel-screen_linux-portable/linux-x86_64
```

## Check the pixels

From your install prefix, run the packaged example. The report file lets you read the result even when stdout is attached to a terminal.

```sh
./bin/framebuffer checksum --report frame.txt
cat frame.txt
```

Expected output:

```text
checksum 3b923f904405dec5
```

Use `./bin/framebuffer.exe` on Cygwin. To see the pattern, run this next command in a SIXEL-capable terminal. Input and output must reach the same terminal. Over SSH, request a PTY.

```sh
./bin/framebuffer terminal
```

Press **q** or **Escape** to exit. If the example falls back to checksum mode, run `./bin/framebuffer terminal --report session.txt` and inspect the file after the program exits. The [diagnosis guide](./docs/adopting.md#diagnosis-and-cleanup) explains the possible results.

## Link your application

For a source build, install a C99 compiler, CMake 3.16 or later, pkg-config, and the development files for libsixel and zlib. Follow the [tested build and link commands](./docs/adopting.md#build-and-link) to install into a writable prefix and compile an external consumer.

If your application uses CMake, give CMake the installed prefix through `CMAKE_PREFIX_PATH`. Link your executable target to the exported library:

```cmake
find_package(sixel-screen CONFIG REQUIRED)
target_link_libraries(my_renderer PRIVATE sixel-screen::sixel-screen)
```

Use `sixel-screen::sixel-screen-static` for the static library. The [complete C example](./example.md) shows where to open a session, submit a frame, poll input and close the terminal.
