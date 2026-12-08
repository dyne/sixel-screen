<!-- SPDX-License-Identifier: MIT
Copyright (c) 2026 Dyne.org foundation
Designed, written and maintained by Denis Roio <jaromil@dyne.org>
-->
# Using sixel-screen as a program’s visual output

Use the installed `<sixel-screen.h>` API to present a CPU framebuffer and receive
typed input. This guide targets version 0.1.0 on Linux/POSIX. The
[public header](../include/sixel-screen.h) defines the contract; the
[API index](api.md) describes every public call, type, status and event.
The [complete example](../examples/framebuffer.c) is compiled and exercised by
`docs_consumer` for both installed link variants.

Start with [build and link](#build-and-link) and [first pixels](#from-launch-to-first-frame).
For integration details, see [pixel storage](#describe-the-pixel-buffer), the
[API index](api.md), [capabilities](#terminal-capabilities-and-what-they-mean-to-your-app),
[PTY requirements](#local-and-ssh-terminals) and
[troubleshooting](#diagnosis-and-cleanup).

## Where the library fits

Use sixel-screen at the point where your program has finished drawing a CPU-readable framebuffer. Your application chooses its output, opens a terminal session when requested, and submits the same pixels it already produces. The library handles terminal discovery, image encoding, placement, frame pacing and terminal input. An application can adopt it in one presenter and keep its drawing routines intact.

A program that draws exclusively into device memory needs to make its pixels readable by the CPU before submission. For a renderer that already produces a CPU buffer, pass a pointer, accessible length, dimensions and row stride. You can reuse the storage after the presentation call returns.

## Build and link

Requirements: a C99 compiler, CMake 3.16 or later, pkg-config, libsixel development
headers/library and zlib development headers/library. The checked environment
uses GCC 14.2, CMake 3.31.6, libsixel 1.8.7-r2 and zlib 1.3.1. Python 3 and Linux
PTYs are needed for tests; `readelf` and `nm` are needed for installed-consumer
checks. Use ccache when available. No server or SSH client is part of the library.

The installation provides the following artifacts.

| Artifact | Downstream use |
| --- | --- |
| `include/sixel-screen.h` | Include the public C types and functions. |
| `libsixel-screen.so` | Link dynamically and arrange for the runtime loader to find the installed library. |
| `libsixel-screen.a` | Link the implementation into your executable and supply its link dependencies. |
| `sixel-screen.pc` | Discover installed include paths, library paths and private static dependencies with pkg-config. |

These blocks use Bash. Set `SOURCE` to the absolute checkout directory,
`BUILD` to a new out-of-tree build directory, `PREFIX` to a writable installation
prefix and `CONSUMER` to a new directory outside the checkout. For dependencies
outside the system search path, first set `PKG_CONFIG_PATH` to the directory
containing `libsixel.pc` and `LD_LIBRARY_PATH` to its shared-library directory.
Keep dependency settings when running the consumer. `CC` defaults to `cc`;
`CCACHE` may name an existing launcher. CMake uses `lib` below so the installed
pkg-config path is predictable.

<!-- docs:install -->
```bash
cmake -S "$SOURCE" -B "$BUILD" -DBUILD_TESTING=OFF \
  -DCMAKE_INSTALL_PREFIX="$PREFIX" -DCMAKE_INSTALL_LIBDIR=lib \
  -DCMAKE_C_COMPILER="${CC:-cc}" -DCMAKE_C_COMPILER_LAUNCHER="${CCACHE:-}"
cmake --build "$BUILD" --verbose
cmake --install "$BUILD"
```

Copy the example and compile against installed headers only. Arrays preserve
the flags emitted by pkg-config; as with conventional pkg-config compiler
commands, choose prefixes without whitespace in their paths.

<!-- docs:consumer -->
```bash
mkdir -p "$CONSUMER"
cp "$SOURCE/examples/framebuffer.c" "$CONSUMER/framebuffer.c"
cd "$CONSUMER"
export PKG_CONFIG_PATH="$PREFIX/lib/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"
read -r -a cflags <<< "$(pkg-config --cflags sixel-screen)"
launcher=()
if [[ -n ${CCACHE:-} ]]; then launcher=("$CCACHE"); fi
"${launcher[@]}" "${CC:-cc}" -std=c99 -Wall -Wextra -Werror \
  "${cflags[@]}" -c framebuffer.c -o framebuffer.o
```

Shared linkage uses the installed DSO and an executable rpath for this prefix:

<!-- docs:shared -->
```bash
cd "$CONSUMER"
read -r -a libs <<< "$(pkg-config --libs sixel-screen)"
libdir=$(pkg-config --variable=libdir sixel-screen)
"${CC:-cc}" framebuffer.o -o framebuffer-shared "${libs[@]}" "-Wl,-rpath,$libdir"
```

Static linkage selects `libsixel-screen.a` explicitly. `--static` expands
private dependencies; it does not force the linker to choose an archive.

<!-- docs:static -->
```bash
cd "$CONSUMER"
read -r -a libs <<< "$(pkg-config --static --libs sixel-screen)"
libdir=$(pkg-config --variable=libdir sixel-screen)
for i in "${!libs[@]}"; do
  if [[ ${libs[i]} == -lsixel-screen ]]; then libs[i]="$libdir/libsixel-screen.a"; fi
done
"${CC:-cc}" framebuffer.o -o framebuffer-static "${libs[@]}"
```

In the checked build the shared flags end in `-lsixel-screen`; static flags add
`-lz` and libsixel's `-L… -lsixel`. That dependency build has no further private
link flags. Other libsixel builds may need more dependencies, which its
pkg-config metadata supplies. Both examples may link zlib and libsixel
dynamically. The static example has no dependency on `libsixel-screen.so`.
Keep dependency DSOs discoverable at runtime. The shared consumer's rpath does
not replace the search path for the DSO's own dependencies.

CMake package users can instead find `sixel-screen` in config mode using the
installed prefix, then link `sixel-screen::sixel-screen` or
`sixel-screen::sixel-screen-static`. The package resolves libsixel through
pkg-config and zlib through `find_package(ZLIB)`.

## From launch to first frame

1. Decide whether this run should use terminal output. Choose any alternative output in application code. Loading the library produces no terminal traffic.
2. Open a session on the interactive terminal's input and output descriptors. The endpoints must reach the same terminal. Over SSH, run the program in a session with a PTY. Keep redirected data output separate.
3. Examine the result. A successful open gives you a session and its selected features. An unsupported terminal, an expired discovery deadline and an I/O failure are distinct cases for your application to handle.
4. Present a full framebuffer. A standard SIXEL receiver displays a palette-encoded picture. A peer that negotiated RGB24 receives lossless rectangles. In either case your program submits the same source frame.
5. Poll for events while the terminal presenter is active, including periods when the image is static. Close the session on normal exit and error paths.

The quick start is [examples/framebuffer.c](../examples/framebuffer.c), copied
and compiled above. Its `draw()` writes one 32-by-24 RGB buffer for both
presenters. `sixel_screen_options` selects stdin/stdout with a 500 ms opening
deadline. The terminal branch calls `sixel_screen_open`,
`sixel_screen_get_capabilities`, `sixel_screen_present`,
`sixel_screen_poll_event` and `sixel_screen_close` in that order. The event loop
records text, named keys, mouse and resize events to a separate file. Type q
or Escape to close. The buffer remains the same on resize; clipping and black
fill belong to the library.

Run from the consumer directory, with stdin and stdout on the same interactive
SIXEL terminal. Both executables accept the same arguments:

<!-- docs:run -->
```bash
./framebuffer-shared terminal --report shared.report
./framebuffer-static terminal --report static.report
```

On an unsupported terminal the sample records `fallback 2` and chooses its
checksum presenter. A silent terminal records `fallback 3` after the opening
deadline. With redirected stdin/stdout it records `fallback absent-tty` without
opening the library session. This fallback is application policy. The explicit
`checksum` launch choice never probes an attached terminal:

<!-- docs:checksum -->
```bash
./framebuffer-shared checksum --report shared-checksum.report
./framebuffer-static checksum --report static-checksum.report
```

The report contains the same checksum for every fallback and explicit checksum
run. Avoid writing reports to the terminal used for drawing. `docs_consumer`
executes these blocks from a clean installation, drives both terminal commands
with synthetic plain and SIXEL+ PTYs, decodes frames and checks typed events.
It also executes the unsupported, silent, redirected and explicit checksum branches.

Use a zero poll timeout when another part of your event loop owns the wait. In an idle scene, a bounded wait avoids busy polling while allowing input and protocol feedback to make progress.

## Describe the pixel buffer

The supported input format is RGB24. Each pixel occupies three successive bytes in red, green, blue order. Rows run from top to bottom and pixels within a row run left to right. Stride is the distance **in bytes** between row starts and can include padding. For positive dimensions, the last byte accessed must fall within the accessible buffer length. The minimum length is:

```text
(height - 1) * stride + width * 3
```

For a 3 × 2 image with a 12-byte stride, the first row uses offsets 0–8 and the second uses 12–20. A 21-byte buffer is sufficient. The library rejects a stride smaller than nine bytes in this example. Carry out dimension arithmetic with overflow checks: require positive dimensions, `width <= SIZE_MAX / 3`, `stride >= width * 3`, and `(height - 1) <= (SIZE_MAX - width * 3) / stride`. The library validates metadata but cannot verify the actual allocation size behind a pointer.

Keep the memory readable and stable throughout `sixel_screen_present`. The caller may overwrite or free it after return, for every result. Retained pixels are copied into library-owned storage. Submit the full source image again on the next change. The library finds the changed region. It can replace pending work when the link falls behind, so a successful submission does not establish that the receiver has displayed that frame.

The viewport aligns the image and canvas at their upper-left corners, clips pixels outside the canvas and fills uncovered pixels black. Use a resize event to allocate a differently sized buffer if the application wants to reflow or scale its content.

## Terminal capabilities and what they mean to your app

| Negotiated mode or feature | Selection and observable behavior |
| --- | --- |
| Standard SIXEL, features 0 | Required base support. First draw sends a palette image with at most 256 colors. Positioned patches require a stable palette, known cell geometry and a terminal that reports DEC origin mode reset. An active or unreported origin mode uses full repaints for changes. Palette changes, resize, uncertain geometry and timed-out output require a full repaint. |
| RGB24 rectangles, value 1 | Lossless RGB24, independently selectable. First draw covers the announced canvas; later changes can use exact pixel rectangles. Without live resize the startup canvas stays fixed. |
| Decoded-frame ACK, value 4 | Independently selectable with standard SIXEL or RGB24. Feedback paces numbered frames. At most two frames occupy the feedback window, plus one replaceable pending source. An ACK reports decoding, not GPU presentation. |
| Vertical scroll copy, value 2 | Selected only with RGB24 and ACK, using the immediately preceding acknowledged canvas. A copy and residual pixels are used only when their complete serialized update is smaller than the corresponding RGB24 update, which may be a patch. An outstanding NAK queues a full repair; copies resume only after valid current history is acknowledged. |
| Live resize, value 16 | Independently selectable. Finish an old packet before announcing geometry and a full frame. Grid-only changes repaint too. Requested pixel dimensions must be positive and at most 4096 per axis. Pixel width must divide evenly by positive columns, and pixel height by positive rows. |

The library discovers standard SIXEL support and selects the intersection of implemented and offered extensions, respecting their dependencies. An SSH connection, terminal name or color setting alone does not establish those capabilities. An application that only needs to draw can use the same presentation path in every supported mode. Inspect selected features when displaying diagnostics or explaining a difference in color, bandwidth or resize behavior.

The maximum production mask is 23, comprising values 1, 2, 4 and 16. An offer
of 31 still selects 23. Cursor-shape value 8 is excluded; terminal mouse input
works independently. Applications do not select a wire mask in the open options.
They choose whether to open the terminal presenter and what to do with its result.

### Colors, damage and measured updates

Always submit the full current source image. Both paths compare owned canvases
and emit no pixel payload for an unchanged image. The library chooses a patch
or repaint; the application does not send damage rectangles. A sparse edit can
still require a full ordinary SIXEL repaint when it changes the adaptive palette.
RGB24 preserves all channels exactly. Ordinary SIXEL's palette quantization can
change colors even when the source bytes are identical across terminals.

The independent receiver replay used a detailed 96-by-90 scene and measured
these incremental wire sizes. Counts include framing and any mode queries in
the update, but exclude the initial capability probe. They describe this
fixture, not a bandwidth guarantee.

| Update | Ordinary SIXEL | SIXEL+ mask 23 |
| --- | ---: | ---: |
| First full frame | 11,759 bytes | 5,088 bytes |
| Single-pixel edit | 524 bytes | 118 bytes |
| Ten-row shift | 11,681 bytes, repaint | 1,282 bytes, copy and residuals |

All 36 replay comparisons passed, across three chunk sizes and full, patch and
scroll updates. Maximum channel error was 7 on the ordinary path and 0 on RGB24.
The [interoperability report](../tests/INTEROPERABILITY.md#independent-deterministic-replay)
describes the independent receiver and comparison coverage.

### Resize observations

Keep polling when no new image is ready. `poll_event` advances queued output,
ACK handling and canvas changes. A resize with `canvas_changed=0` reports a
local tty request, including an unsupported request or one blocked by output
or feedback. It does not claim that the peer has accepted a new canvas.
A resize with `canvas_changed=1` reports geometry after its first complete frame
has been written. It still does not establish that the receiver decoded or
displayed the frame. With live resize selected, `sixel_screen_get_capabilities`
reports the last complete on-wire canvas. Unseen changes can coalesce.

An RGB24 session without live resize keeps its startup canvas and still reports
local tty resize events. With live resize, old output finishes before the new
geometry and full clipped/black-filled image. An application can reflow its
renderer using the event, or keep the same source buffer as the example does.
Ordinary SIXEL derives pixel-less local resize dimensions from known cell sizes
or 8-by-16 defaults. Check event units and geometry rather than assuming a
particular font or cell size.

## Local and SSH terminals

Use descriptors which reach the same interactive terminal. The library borrows
them; it neither starts a terminal nor establishes SSH. On a local tty it uses
termios and size queries while negotiating with the receiver. Over SSH, arrange
for a PTY on the remote application and an intact path for both image bytes and
terminal replies. A shell connection without a PTY or a redirected stdout is
not sufficient. Treat terminal multiplexers or other intermediaries as another
capability boundary and inspect the negotiated result on that actual path.

The sample's redirected-stream branch checks `isatty` before opening and chooses
checksum output. Selecting `checksum` explicitly skips opening even when a
capable PTY is attached, so the tty receives zero bytes, including probes.
Selecting `terminal` permits the opening probes. On UNSUPPORTED or opening
TIMEOUT the example then chooses checksum output. Other applications can
report an error, ask their user to choose, or select a different presenter.
No fallback is performed inside the library.

### Recorded live compatibility

The live checks on 7 December 2026 used a private Xvfb display. They are
separate observations from the synthetic PTY and headless replay tests.

| Receiver and route | Selected features | Observed result |
| --- | ---: | --- |
| Debian XTerm 398-1 / XTerm(398), local PTY | 0 | Scene channel error at most 7; text, Up, mouse motion/press/release, local resize and clean close passed. |
| sixel-desktop 0.1.0, SSH PTY | 23 | Exact scene colors; the same input checks, committed live-resize event and clean close passed. |

The desktop source was commit `cdad88dae784fb43492f052c3754ddcead57f298`.
Both receivers showed the same 32-by-24 scene before and after a native window
resize. Screenshots compared 640 scene pixels and excluded the top-left
8-by-16 cursor cell. Independent deterministic replay compared every pixel.
These observations do not certify every receiver version or every SSH setup.

The distro OpenSSH 10.0p2 server authenticated but could not establish a PTY
under the non-root sandbox's login-accounting rules. The passing desktop check
used an existing test-only OpenSSH 10.3p1 build with login accounting disabled
and already-owned PTY permissions preserved. No host installation or privilege
elevation was used. The distro-server PTY route remains unverified. For a failed
remote launch, check SSH's PTY/session diagnostics before attributing the result
to SIXEL negotiation. See the [live interoperability report](../tests/INTEROPERABILITY.md#live-receivers)
for prerequisites, coverage and the historical test setup.

## Input and ownership of the terminal

Keep session calls on one application thread. During the session the library owns reads from its terminal input. Let the application's input loop consume typed library events. Concurrent reads from the same terminal can steal key bytes or acknowledgments. Arrange for logs to go to a file or another endpoint while drawing. Interleaving diagnostic text with a terminal image packet can damage the picture.

- **Keyboard.** Handle text input and named keys such as arrows. Use modifier information when the terminal supplies it. Design commands around the key information that a terminal can report, including standalone Escape.
- **Mouse.** Handle button, motion and wheel events. Inspect the reported coordinate unit before hit-testing. A terminal may report cells or pixels. An application drawing to a clipped image should also check that the location lies inside its content.
- **Resize.** Read `canvas_changed` and geometry to distinguish local tty requests from completed canvas transitions before resizing application storage.
- **Protocol feedback.** Detection replies and frame acknowledgments belong to the library. Your application handles disconnect and error results through its ordinary session lifecycle.

## Diagnosis and cleanup

| Symptom | Check | Application action |
| --- | --- | --- |
| Opening reports UNSUPPORTED | Confirm stdin/stdout are ttys reaching the same terminal; inspect the open result rather than TERM alone. The fixture records `fallback 2` for a peer without SIXEL. | Choose another output or report the result. Failed open returns a NULL session and restores acquired modes; there is no session to release. |
| Opening returns TIMEOUT, locally or over SSH | Check the opening deadline, PTY allocation, return path and competing readers. The silent-peer fixture records `fallback 3` after the sample's 500 ms deadline. | Choose a fallback or report TIMEOUT. Failed open returns NULL; application reads may resume, but bytes consumed during discovery are not replayed. |
| Redirected run displays no image | Check `isatty` on the chosen descriptors. The sample records `fallback absent-tty` before calling open. | Keep redirected data separate from display I/O, or deliberately use another presenter. |
| An image appears slanted or colors are exchanged | Compare the byte stride and channel order with a small red, green and blue test image. | Pass the byte distance between rows and convert to a supported pixel format if necessary. |
| Colors differ on two terminals | Inspect the selected RGB24 feature and the source buffer. | Allow for palette quantization on a plain terminal. Use an RGB24-capable peer when exact colors matter. |
| A small edit repaints the whole image | Check selected features, palette changes, cell geometry, DEC origin mode and recent resize/write timeout; compare with the fixture's update sizes above. | Continue submitting full source frames. Let the library choose a safe patch or repaint; do not assume every edit saves bytes. |
| Scrolling does not emit copies | Check that RGB24, ACK and scroll values are all selected, and that the latest complete frame has been acknowledged. The complete copy/residual update must also be smaller than the corresponding RGB24 update, which may be a patch. | Keep polling and submit the current source; allow full repair after a NAK or missing-feedback timeout. |
| Resize changes local size but not canvas | Inspect `canvas_changed`, the live-resize feature and capabilities. The ordinary live XTerm report has a local event; the desktop report has a committed event. | Reflow or keep the source buffer according to application policy. With RGB24 and no live resize, stay within the fixed startup canvas. |
| Mouse hits the wrong location | Inspect the event’s coordinate units and the current source and canvas dimensions. | Map the reported point into the app's coordinates before hit-testing. |
| Input or frames stall | Check that event polling continues while the picture is static and no other reader consumes terminal replies. `poll_event` TIMEOUT means no event and leaves event storage unchanged. | Service one session from one thread; on a poll timeout continue the loop without reading the old event. |
| `present` returns TIMEOUT on a slow link | Check the write result and continue polling; presentation waits at most 1000 ms, and the library retains any started packet. | Reuse the caller's pixel storage after return. Advance pending output through polling; avoid a busy retry loop. Treat OK as accepted, not displayed. |
| A remote session disconnects | Check for DISCONNECTED or IO_ERROR from session calls; polling delivers complete queued events before DISCONNECTED. SSH session diagnostics can distinguish transport loss from a failed PTY allocation. | Stop submitting frames and close the active session once from the owning thread. Report a close error separately. |
| The terminal shows stray text during drawing | Check whether application logs or another presenter write to the same endpoint. | Give the session exclusive drawing output and route logs elsewhere. |
| Close returns IO_ERROR | Check the returned cleanup status separately from the preceding operation. A broken transport can prevent cancellation or restoration. | Treat the session as invalid after close even on error. Keep ownership of borrowed descriptors and handle any remaining terminal recovery in the application. |

On ordinary exit paths, close an active session before handing terminal I/O back
to another component. Close restores saved termios and modes according to the
header contract, discards unread buffered input and cancels pending output
without waiting for ACKs. It waits at most 100 ms for partial-packet cancellation
on a writable terminal. Borrowed descriptors remain open. After close returns,
the application may resume terminal I/O; no further call may use that session.
Arrange orderly shutdown from the owning thread. Do not call session functions
from a signal handler, and do not expect fatal termination to restore the tty.

The sample's separate report is useful for terminal and fallback paths. Successful
terminal runs begin with `open FEATURES WIDTH HEIGHT`, record typed input and
end with `close 0`. Unsupported, silent and redirected runs record their fallback
and the same checksum. Keep diagnostic output away from the drawing tty,
including stderr when it points there. The sample uses stdout for image bytes.
Print any terminal diagnostics after cleanup.
