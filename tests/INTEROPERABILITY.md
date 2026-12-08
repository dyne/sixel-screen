<!-- SPDX-License-Identifier: MIT
Copyright (c) 2026 Dyne.org foundation
Designed, written and maintained by Denis Roio <jaromil@dyne.org>
-->
# Receiver interoperability

These fixtures exercise independent terminal receivers. The portable build
works without a GUI, SSH server or receiver checkout.

## Independent deterministic replay

Supply a read-only sixel-desktop checkout explicitly:

```sh
cmake -S . -B build -DCMAKE_C_COMPILER_LAUNCHER=ccache \
  -DSIXEL_SCREEN_RECEIVER_SOURCE=/absolute/path/to/sixel-desktop
cmake --build build
ctest --test-dir build -R receiver_replay --output-on-failure
```

Without that option, CTest reports `receiver_replay` as skipped with the missing
prerequisite.

`receiver_present.c` uses only the public sender API. The replay adapter builds
the independent VT, palette and SIXEL implementations directly from the
specified receiver checkout. No receiver code is copied into this project.
The fixture captures full, single-pixel patch and shifted-row updates, replays
each complete capture in chunks of 1, 7 and 4096 bytes, and compares every pixel
with a separately generated expected image. Plain SIXEL allows eight channel
levels for quantization/percentage palettes. RGB24 requires exact equality.
The extended stream must contain an actual scroll-copy command.

Observed with sixel-desktop 0.1.0, source commit
`cdad88dae784fb43492f052c3754ddcead57f298`: 36 comparisons passed. The detailed
96-by-90 fixture produced these incremental wire sizes. Counts include framing
and any mode queries in the update, but exclude the initial capability probe.

| Update | Ordinary SIXEL | SIXEL+ mask 23 |
|---|---:|---:|
| First full frame | 11,759 bytes | 5,088 bytes |
| Single-pixel edit | 524 bytes | 118 bytes |
| Ten-row shift | 11,681 bytes (repaint) | 1,282 bytes (copy and residuals) |

The maximum decoded channel error was 7 for ordinary SIXEL and 0 for RGB24.
With scrolling margins and DEC origin mode active, the single-pixel edit used
a full repaint of 11,824 bytes. The unreported-origin case took the same path.
Wire sizes depend on the scene and update pattern.

## Live receivers

`live_receivers.py` is an explicitly invoked Linux smoke harness. It uses a
private Xvfb display with XTEST, real XTerm and sixel-desktop executables,
fixed X fonts, Python Xlib, and an owned loopback-only SSH server. Build
sixel-desktop from its read-only source into a separate output directory,
using its documented SDL3/SDL3_ttf/libssh2 dependencies. Build the framebuffer
example as an external consumer of a staged installation, as `launch_matrix`
does for both link variants. Then supply the actual tool paths:

```sh
python3 tests/live_receivers.py \
  --xterm /absolute/path/to/xterm \
  --desktop /absolute/path/to/sixel-desktop \
  --example /absolute/path/to/installed-consumer/framebuffer \
  --evidence /absolute/path/to/new-evidence-directory \
  --font-path /absolute/path/to/X11/misc \
  --dependency-libdir /absolute/path/to/libsixel/lib
```

Python Xlib must be on the selected interpreter's module path. XTerm uses a
VT340 profile and the fixed font. `terminal_capture.py` transparently bridges
the real terminal to the sample, retains host bytes, and forwards PTY size.
The desktop connects through SSH only to the server created by the harness.
It records host bytes, replies and its session report.

Observed live results on Xvfb, depth 24:

| Receiver | Selected features | Scene channel error | Input, resize, exit |
|---|---:|---:|---|
| Debian XTerm 398-1 / XTerm(398) | 0 | 7 | Passed |
| sixel-desktop 0.1.0, commit above | 23 | 0 | Passed |

Both showed the same 32-by-24 sample scene before and after a native window
resize. Native screenshots check 640 scene pixels. The top-left 8-by-16 cell
is excluded because a receiver may composite its text cursor there. The
headless independent replay checks every pixel. Keyboard text, the Up key,
mouse motion/press/release and the final q reach the sample through each real
receiver. The desktop reports committed live-resize geometry. XTerm reports
the local terminal size. Both samples close successfully.

The distro OpenSSH 10.0p2 server authenticated but could not establish a PTY
under the non-root sandbox's login-accounting rules. The passing desktop run
used the existing test-only OpenSSH 10.3p1 build with login accounting disabled
and already-owned PTY permissions preserved. No privilege elevation or host
installation was used. Override these paths when that test build is needed:

```sh
# Append to the live harness command:
--sshd /absolute/path/to/test/sshd \
--sshd-session /absolute/path/to/test/sshd-session \
--sshd-auth /absolute/path/to/test/sshd-auth
```

The distro-server live path remains unverified. Missing display, receiver or
SSH prerequisites cause this explicit smoke invocation to fail. The harness
stores exact commands, versions/settings through the execution evidence,
screenshots and reports. It removes its ephemeral private keys after settling
owned processes.
`--fail-after-open xterm` and `--fail-after-open sixel-desktop` exercise cleanup
after a deliberate failure. Their expected process exit is nonzero. The saved
summary must show `descendantsSettled` and `privateKeysRemoved` as true.
