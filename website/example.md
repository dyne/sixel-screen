# Framebuffer example

One renderer produces an RGB24 test pattern. The `terminal` path submits that buffer to sixel-screen. The `checksum` path reads the same bytes without opening a terminal, which makes it useful in a headless test.

[Download framebuffer.c](./examples/framebuffer.c) or [run the packaged example](./start.md). To compile it against your installation, use the [shared or static link commands](./docs/adopting.md#build-and-link).

## Follow the frame

1. **Draw.** The example writes red, green and blue bytes for each pixel. Its rows are tightly packed. If your renderer pads rows, pass the actual stride in bytes.
2. **Open.** Both file descriptors must reach the same terminal. The application decides when to use a fallback.
3. **Present and poll.** Keep polling even when the picture is static. A poll can finish sending queued output and receive keyboard, mouse or resize events. The example submits its frame again on resize.
4. **Close.** After a successful open, release the session on every exit path. Let the library restore terminal modes before writing normal output.

## Complete source

<<< @/../examples/framebuffer.c{c}

## Draw the homepage landscape

The [landscape sample](./examples/landscape.c) fills a 384 × 240 RGB24 buffer. Its standalone entry point writes a PPM image so you can inspect the input pixels without a SIXEL receiver.

```sh
cc -std=c99 landscape.c -lm -o landscape
./landscape > landscape.ppm
```

To present that scene in your application, pass the pixels to the session with a width of 384, a height of 240 and a stride of 1,152 bytes. The buffer occupies 276,480 bytes. The [frame layout contract](./docs/adopting.md#describe-the-pixel-buffer) explains how to calculate the accessible length for padded rows.
