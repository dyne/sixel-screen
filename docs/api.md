<!-- SPDX-License-Identifier: MIT
Copyright (c) 2026 Dyne.org foundation
Designed, written and maintained by Denis Roio <jaromil@dyne.org>
-->
# Installed C API index

All declarations are in [sixel-screen.h](../include/sixel-screen.h). This index
supplements the header's precise queue, recovery and mode-restoration contract.
See the [adoption guide](adopting.md) for executable installation and link commands.

## Calls

| Public call | Contract |
| --- | --- |
| `sixel_screen_version(void)` | Returns an immutable NUL-terminated library-owned version string for process lifetime. Do not free it. No I/O; any thread. |
| `sixel_screen_open(const sixel_screen_options *, sixel_screen_session **)` | Copies options and opens on borrowed terminal descriptors. On success sets the session; on failure sets it to NULL and restores modes. Non-tty descriptors fail without protocol output. |
| `sixel_screen_get_capabilities(sixel_screen_session *, sixel_screen_capabilities *)` | Copies selected features and geometry to caller storage. No I/O; returns OK or INVALID_ARGUMENT. |
| `sixel_screen_present(sixel_screen_session *, const sixel_screen_frame *)` | Accepts a source image, copying anything retained. OK means accepted; pending images may be replaced. Returns INVALID_ARGUMENT, NO_MEMORY, IO_ERROR, DISCONNECTED, TIMEOUT or UNSUPPORTED as described in the header. |
| `sixel_screen_poll_event(sixel_screen_session *, int, sixel_screen_event *)` | Delivers one application event and services protocol/output work. Nonnegative timeout in ms; zero never waits. OK initializes the event; TIMEOUT leaves it unchanged. Other results: INVALID_ARGUMENT, IO_ERROR, DISCONNECTED, NO_MEMORY. |
| `sixel_screen_close(sixel_screen_session *)` | Cancels pending output, restores modes/termios and frees the session. Descriptors stay open. Returns OK or IO_ERROR; NULL is a successful no-op. The session is invalid after return even on error. |

## Result statuses

`sixel_screen_result` has these statuses; test symbolic values in application
code rather than the numeric values printed by the sample:

| Status | Meaning and action |
| --- | --- |
| `SIXEL_SCREEN_OK` | Operation succeeded; inspect the initialized output where applicable. |
| `SIXEL_SCREEN_INVALID_ARGUMENT` | Invalid pointer, metadata, option or timeout; correct the call. |
| `SIXEL_SCREEN_UNSUPPORTED` | Opening found no usable SIXEL, or presentation found an oversized canvas; choose another output or supported geometry. |
| `SIXEL_SCREEN_TIMEOUT` | No timely opening reply, write deadline expired, or event wait ended; interpret in the context of that call. |
| `SIXEL_SCREEN_IO_ERROR` | Terminal I/O, cancellation or restoration failed; close any active session and report separately. |
| `SIXEL_SCREEN_NO_MEMORY` | Allocation failed; close or handle resource pressure in application code. |
| `SIXEL_SCREEN_DISCONNECTED` | Transport closed; complete queued events precede this result from polling. Close the session. |

## Types, fields and feature constants

| Public type or macro | Description |
| --- | --- |
| `SIXEL_SCREEN_VERSION` | Compile-time header version string; compare with the runtime version query when diagnosing an installation. |
| `SIXEL_SCREEN_API` | Public visibility annotation for declarations, not a feature switch. |
| `SIXEL_SCREEN_H` | Header include guard. |
| `sixel_screen_session` | Opaque library-owned session, released only with close. |
| `sixel_screen_options` | Borrowed `input_fd`, `output_fd` and positive finite `startup_timeout_ms`. Keep both descriptors valid until close returns. |
| `sixel_screen_frame` | Borrowed `pixels`, positive `width`/`height`, byte `stride` and accessible byte `length`; see [buffer arithmetic](adopting.md#describe-the-pixel-buffer). |
| `sixel_screen_capabilities` | `features` mask, pixel `canvas_width`/`canvas_height`, cell `columns`/`rows` (zero if unknown). Live dimensions advance after a complete new-canvas frame is written, not after decoding or display. |
| `enum sixel_screen_feature` | Negotiated production feature bits listed below; zero features is ordinary SIXEL. |
| `SIXEL_SCREEN_RGB24` | Bit 1: lossless RGB24 rectangles. |
| `SIXEL_SCREEN_SCROLL_COPY` | Bit 2: vertical row copies; requires RGB24 and ACK. |
| `SIXEL_SCREEN_ACK` | Bit 4: decoded-frame feedback and bounded pacing. |
| `SIXEL_SCREEN_LIVE_RESIZE` | Bit 16: canvas changes at frame boundaries. |

The production maximum mask is 23. Bit 8 (cursor shapes) is not selected.
Mouse input does not require cursor shapes. Source (0,0) maps to canvas (0,0);
larger images clip and uncovered canvas pixels are black. Ordinary SIXEL
quantizes to at most 256 colors. Canvas dimensions are bounded to 4096 pixels
per axis. RGB24 without live resize keeps its startup canvas. Live resize
accepts positive pixel dimensions up to 4096 per axis divisible by positive
columns/rows; invalid requests remain observable as local events.

## Events and input constants

`sixel_screen_event` stores `type`, a `uint32_t modifiers` mask and the matching
`data` union member. All event storage belongs to the caller; no payload has a
borrowed pointer. Read only the union member selected by `type`.

| `sixel_screen_event_type` value | Payload |
| --- | --- |
| `SIXEL_SCREEN_EVENT_TEXT` | `data.text.utf8[4]` and `length` (1–4): one validated Unicode scalar, without a NUL terminator. Invalid bytes become U+FFFD. Incomplete scalars wait for more bytes. |
| `SIXEL_SCREEN_EVENT_KEY` | `data.key.code`, a `sixel_screen_key` below. No key-release event is implied. |
| `SIXEL_SCREEN_EVENT_MOUSE` | `data.mouse.action`, `unit`, zero-based `x`/`y`, `button` (1 left, 2 middle, 3 right, 0 absent), signed `wheel` (positive up, negative down). |
| `SIXEL_SCREEN_EVENT_RESIZE` | `data.resize.columns`, `rows`, `pixel_width`/`pixel_height` (zero if unknown), `canvas_changed`. Zero reports a local request, including blocked/unsupported geometry; one reports the canvas after its first complete frame is written. Changes may coalesce. |

| Public enum | Values and interpretation |
| --- | --- |
| `enum sixel_screen_modifier` | `SIXEL_SCREEN_SHIFT` (1), `SIXEL_SCREEN_ALT` (2), `SIXEL_SCREEN_CONTROL` (4). Only terminal-reported modifiers are available. C0 letter controls produce CONTROL with lowercase text. |
| `sixel_screen_mouse_action` | `SIXEL_SCREEN_MOUSE_PRESS`, `SIXEL_SCREEN_MOUSE_RELEASE`, `SIXEL_SCREEN_MOUSE_MOVE`, `SIXEL_SCREEN_MOUSE_WHEEL`. Extra buttons and horizontal wheels are ignored. |
| `sixel_screen_coordinate_unit` | `SIXEL_SCREEN_CELLS` or `SIXEL_SCREEN_PIXELS` when pixel reporting is confirmed. These are terminal coordinates; check content bounds before hit-testing. |
| `sixel_screen_key` | Named controls, navigation and function keys below. Unsupported sequences are ignored. |

| Key constants | Meaning |
| --- | --- |
| `SIXEL_SCREEN_KEY_ESCAPE`, `SIXEL_SCREEN_KEY_ENTER`, `SIXEL_SCREEN_KEY_TAB`, `SIXEL_SCREEN_KEY_BACKSPACE` | Named control keys. Escape has a 25 ms ambiguity window across polls; a following ordinary key can become ALT. |
| `SIXEL_SCREEN_KEY_UP`, `SIXEL_SCREEN_KEY_DOWN`, `SIXEL_SCREEN_KEY_LEFT`, `SIXEL_SCREEN_KEY_RIGHT` | Arrow keys. |
| `SIXEL_SCREEN_KEY_HOME`, `SIXEL_SCREEN_KEY_END`, `SIXEL_SCREEN_KEY_INSERT`, `SIXEL_SCREEN_KEY_DELETE`, `SIXEL_SCREEN_KEY_PAGE_UP`, `SIXEL_SCREEN_KEY_PAGE_DOWN` | Navigation/editing keys. |
| `SIXEL_SCREEN_KEY_F1`, `SIXEL_SCREEN_KEY_F2`, `SIXEL_SCREEN_KEY_F3`, `SIXEL_SCREEN_KEY_F4`, `SIXEL_SCREEN_KEY_F5`, `SIXEL_SCREEN_KEY_F6`, `SIXEL_SCREEN_KEY_F7`, `SIXEL_SCREEN_KEY_F8`, `SIXEL_SCREEN_KEY_F9`, `SIXEL_SCREEN_KEY_F10`, `SIXEL_SCREEN_KEY_F11`, `SIXEL_SCREEN_KEY_F12` | Function keys; modifiers are retained when supplied. |

## Threading, deadlines and cleanup

One application thread owns every session call, including close; calls must
not overlap. No call is async-signal-safe. Arrange normal-thread cleanup from
signal handling, as the example does. Fatal termination cannot guarantee
terminal restoration. Only the version query is documented for any thread.

Opening uses the positive monotonic deadline from the options. Presentation
waits at most 1000 ms for writes. A timed-out owned packet is completed before
another frame starts; poll regularly to advance it. ACK pacing keeps at most
two outstanding frames and one replaceable owned pending source, bounded to
4096-by-4096 RGB24 (48 MiB). Missing feedback expires 3000 ms after a complete
packet/marker write and requires a full repaint. Poll's nonnegative timeout is
a monotonic maximum wait; protocol work at zero timeout is bounded to 8192
reader iterations. A standalone Escape can need later polls before delivery.

Stop other terminal readers/writers before open and leave the library sole
owner until close returns. A failed open restores modes, but may have consumed
input/protocol bytes which are not replayed; unread bytes remain available.
Resume application I/O after failed open or after close. Close discards unread
library-buffered input and pending output, rather than waiting for ACKs. It
waits at most 100 ms to cancel a partial packet on a writable terminal and
reports IO_ERROR on cancellation or restoration failure. Always close an
active session on ordinary success and error exits; never use it again after
close. The caller closes its own descriptors separately.
