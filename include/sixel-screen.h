/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Dyne.org foundation
 * Designed, written and maintained by Denis Roio <jaromil@dyne.org>
 */
#ifndef SIXEL_SCREEN_H
#define SIXEL_SCREEN_H

#include <stddef.h>
#include <stdint.h>

#include <sixel-screen-version.h>

/* Linux/POSIX shared-library visibility. Private implementation symbols use
 * hidden visibility; public declarations override it in both link variants. */
#if defined(__GNUC__) || defined(__clang__)
#define SIXEL_SCREEN_API __attribute__((visibility("default")))
#else
#define SIXEL_SCREEN_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* Return the library's semantic version as an immutable, NUL-terminated
 * string. The library owns it for the process lifetime; do not free it.
 * This query performs no terminal I/O and may be called from any thread. */
SIXEL_SCREEN_API const char *sixel_screen_version(void);

/* Session types are private to the implementation. */
typedef struct sixel_screen_session sixel_screen_session;

typedef enum sixel_screen_result {
    SIXEL_SCREEN_OK = 0,
    SIXEL_SCREEN_INVALID_ARGUMENT,
    SIXEL_SCREEN_UNSUPPORTED,
    SIXEL_SCREEN_TIMEOUT,
    SIXEL_SCREEN_IO_ERROR,
    SIXEL_SCREEN_NO_MEMORY,
    SIXEL_SCREEN_DISCONNECTED
} sixel_screen_result;

/* Byte-packed R,G,B channels, top-to-bottom rows, left-to-right columns.
 * width and height must be nonzero. stride is bytes between row starts and
 * must be at least width*3. length is the accessible allocation length from
 * pixels, and must cover (height-1)*stride + width*3; final-row padding is
 * not required. All arithmetic must fit size_t. pixels must be non-NULL and
 * refer to at least length accessible bytes. Invalid metadata is rejected
 * before any pixel access; the library cannot verify an allocation's size. */
typedef struct sixel_screen_frame {
    const unsigned char *pixels;
    size_t width;
    size_t height;
    size_t stride;
    size_t length;
} sixel_screen_frame;

enum sixel_screen_feature {
    SIXEL_SCREEN_RGB24 = 1u,
    SIXEL_SCREEN_SCROLL_COPY = 2u,
    SIXEL_SCREEN_ACK = 4u,
    SIXEL_SCREEN_LIVE_RESIZE = 16u
};

typedef struct sixel_screen_capabilities {
    uint32_t features; /* Selected production SIXEL+ paths; zero for SIXEL. */
    size_t canvas_width; /* Pixels; last complete on-wire canvas with live resize. */
    size_t canvas_height;
    size_t columns; /* Terminal cells; zero when unknown. */
    size_t rows;
} sixel_screen_capabilities;

typedef struct sixel_screen_options {
    int input_fd;
    int output_fd;
    int startup_timeout_ms; /* Positive, finite monotonic opening deadline. */
} sixel_screen_options;

typedef enum sixel_screen_event_type {
    SIXEL_SCREEN_EVENT_TEXT,
    SIXEL_SCREEN_EVENT_KEY,
    SIXEL_SCREEN_EVENT_MOUSE,
    SIXEL_SCREEN_EVENT_RESIZE
} sixel_screen_event_type;

enum sixel_screen_modifier {
    SIXEL_SCREEN_SHIFT = 1u,
    SIXEL_SCREEN_ALT = 2u,
    SIXEL_SCREEN_CONTROL = 4u
};

typedef enum sixel_screen_key {
    SIXEL_SCREEN_KEY_ESCAPE,
    SIXEL_SCREEN_KEY_ENTER,
    SIXEL_SCREEN_KEY_TAB,
    SIXEL_SCREEN_KEY_BACKSPACE,
    SIXEL_SCREEN_KEY_UP,
    SIXEL_SCREEN_KEY_DOWN,
    SIXEL_SCREEN_KEY_LEFT,
    SIXEL_SCREEN_KEY_RIGHT,
    SIXEL_SCREEN_KEY_HOME,
    SIXEL_SCREEN_KEY_END,
    SIXEL_SCREEN_KEY_INSERT,
    SIXEL_SCREEN_KEY_DELETE,
    SIXEL_SCREEN_KEY_PAGE_UP,
    SIXEL_SCREEN_KEY_PAGE_DOWN,
    SIXEL_SCREEN_KEY_F1,
    SIXEL_SCREEN_KEY_F2,
    SIXEL_SCREEN_KEY_F3,
    SIXEL_SCREEN_KEY_F4,
    SIXEL_SCREEN_KEY_F5,
    SIXEL_SCREEN_KEY_F6,
    SIXEL_SCREEN_KEY_F7,
    SIXEL_SCREEN_KEY_F8,
    SIXEL_SCREEN_KEY_F9,
    SIXEL_SCREEN_KEY_F10,
    SIXEL_SCREEN_KEY_F11,
    SIXEL_SCREEN_KEY_F12
} sixel_screen_key;

typedef enum sixel_screen_mouse_action {
    SIXEL_SCREEN_MOUSE_PRESS,
    SIXEL_SCREEN_MOUSE_RELEASE,
    SIXEL_SCREEN_MOUSE_MOVE,
    SIXEL_SCREEN_MOUSE_WHEEL
} sixel_screen_mouse_action;

typedef enum sixel_screen_coordinate_unit {
    SIXEL_SCREEN_CELLS,
    SIXEL_SCREEN_PIXELS
} sixel_screen_coordinate_unit;

typedef struct sixel_screen_event {
    sixel_screen_event_type type;
    uint32_t modifiers; /* Only modifiers reported by the terminal. */
    union {
        struct {
            unsigned char utf8[4]; /* One Unicode scalar, no NUL terminator. */
            size_t length; /* 1..4 bytes. */
        } text;
        struct { sixel_screen_key code; } key;
        struct {
            sixel_screen_mouse_action action;
            sixel_screen_coordinate_unit unit;
            size_t x; /* Zero-based coordinate in the reported unit. */
            size_t y;
            unsigned int button; /* 1 left, 2 middle, 3 right; 0 if absent. */
            int wheel; /* Signed steps: positive up, negative down. */
        } mouse;
        struct {
            size_t columns;
            size_t rows;
            size_t pixel_width; /* Zero when unknown. */
            size_t pixel_height;
            int canvas_changed; /* First new-canvas frame completely written. */
        } resize;
    } data;
} sixel_screen_event;

/* One application thread owns every call on a session, including close;
 * calls must not overlap. No calls are async-signal-safe. The caller handles
 * interruption by arranging normal-thread close; fatal termination cannot
 * guarantee restoration of terminal state.
 *
 * Open only when the application chooses terminal output. Descriptors are
 * borrowed, never closed, and must remain valid until close returns. The app
 * must stop other reads/writes before open. The library becomes sole reader
 * during open and the active session, preserving application input from a
 * successful handshake for poll_event. On failure it restores terminal modes
 * but may already have consumed input bytes, complete protocol replies and
 * partial control sequences while awaiting DA1. Those consumed bytes are not
 * replayed on failure; unread bytes remain on the descriptor. The app may resume
 * reading immediately after failed open. *out is NULL on failure. Options are
 * copied during the call. Non-tty descriptors fail without protocol output.
 * UNSUPPORTED means no usable SIXEL; TIMEOUT means no timely negotiation;
 * IO_ERROR/DISCONNECTED indicate terminal failure, NO_MEMORY allocation failure,
 * INVALID_ARGUMENT invalid options. Loading/linking performs no terminal I/O. */
SIXEL_SCREEN_API sixel_screen_result sixel_screen_open(const sixel_screen_options *options,
                                      sixel_screen_session **out);

/* Copy current negotiated capabilities into caller-owned storage. With live
 * resize, dimensions advance after a complete new-geometry frame is written;
 * they do not claim decoded-frame feedback or GPU presentation. Returns
 * OK, or INVALID_ARGUMENT for NULL arguments. No terminal I/O. */
SIXEL_SCREEN_API sixel_screen_result sixel_screen_get_capabilities(
    sixel_screen_session *session, sixel_screen_capabilities *out);

/* Submit a frame. Caller keeps metadata/pixels readable and unchanged during
 * this call only and may reuse/free them immediately on return, for every
 * result. Any retained pixels are copied into library-owned storage. OK means
 * accepted, not necessarily decoded by the peer. The bounded queue may replace
 * an older pending frame with this frame; it never replaces a started packet.
 * Invalid frames return INVALID_ARGUMENT before pixel access. Other results:
 * NO_MEMORY, IO_ERROR, DISCONNECTED, TIMEOUT. Source (0,0) maps to canvas (0,0),
 * larger images clip and uncovered canvas pixels are black. Ordinary SIXEL
 * quantizes RGB24 to at most 256 colors. Canvas storage is bounded to 4096
 * pixels per axis; an oversized canvas returns UNSUPPORTED without output.
 * Presentation waits at most 1000 ms for terminal writes. A timed-out owned
 * packet is finished before another frame is submitted. The SIXEL scrolling
 * mode is restored on close from its reported state (reset if unreported).
 * The ordinary path retains one owned RGB canvas for damage comparison:
 * identical canvases emit no pixel payload. Stable adaptive palettes and exact
 * cell geometry permit smaller positioned patches when the terminal reports
 * DEC origin mode reset. Uncertain placement, resize,
 * palette changes and timed-out output require a full repaint. Pixel-less
 * local resizes derive canvas dimensions from known cells or 8-by-16 defaults.
 * Negotiated RGB24 delivers lossless pixels on a fixed startup canvas when
 * live resize is absent. Its first image covers the whole announced canvas;
 * later images can replace an exact pixel rectangle, with identical canvases
 * skipped. Timed-out RGB24 output also requires a full repaint.
 * With decoded-frame ACK selected, at most two frames occupy the feedback
 * window, including any started packet. One replaceable owned pending source
 * retains at most 4096 columns by 4096 rows (48 MiB of RGB24). New submissions
 * replace only that pending source, never an encoded packet already queued.
 * Submissions behind a blocked packet are accepted without waiting for it.
 * Missing feedback expires 3000 ms after a complete packet/marker write and
 * forces a full repaint. Damage history requires ACK of the latest completely
 * written frame. ACKs are cumulative through an outstanding ID; stale replies
 * have no effect. Poll events regularly to advance pending output even when
 * there are no new submissions. Closing cancels output and discards pending
 * sources rather than waiting for feedback.
 * With scroll selected, copies use only the immediately preceding acknowledged
 * canvas and only when their complete serialized update is smaller than RGB.
 * The latest bounded source remains owned after transmission, sharing storage
 * with the pending image, so an outstanding NAK can queue a full repair without
 * another submission. Started older packets finish first. Their delayed ACKs
 * cannot restore rejected history; a complete current-generation frame must
 * be acknowledged before copies resume.
 * Live resize also retains the single latest bounded source, including when
 * ACK is absent. Positive pixel dimensions up to 4096 per axis, divisible by
 * positive columns/rows, are accepted from the PTY. Invalid requests leave the
 * last accepted geometry in force and remain observable as local events.
 * Finish the old packet/marker before new geometry and a full clipped/black-
 * filled frame. Grid-only changes also repaint. Old ACK slots keep their pacing
 * bounds while losing authority over the new canvas. Changes can coalesce
 * while output/feedback is blocked; poll_event alone can complete the resize. */
SIXEL_SCREEN_API sixel_screen_result sixel_screen_present(sixel_screen_session *session,
                                        const sixel_screen_frame *frame);

/* Deliver one application event, consuming protocol feedback internally.
 * timeout_ms >= 0 sets a monotonic maximum wait; zero is nonblocking.
 * OK initializes *out; TIMEOUT means no event and leaves *out unchanged.
 * Other results: INVALID_ARGUMENT, IO_ERROR, DISCONNECTED, NO_MEMORY.
 * Event storage belongs to the caller, with no borrowed payload pointers.
 * Text holds one validated UTF-8 scalar; malformed bytes become U+FFFD. Incomplete
 * scalars wait for more bytes. C0 letter controls report CONTROL with lowercase
 * text; Enter, Tab, Backspace and Escape have named key events. Xterm/VT arrows,
 * navigation and F1-F12 sequences report modifiers when supplied. Unsupported
 * key/control sequences are ignored. Text and keys imply no key-release event.
 * A standalone Escape has a 25 ms ambiguity window, retained across polls;
 * a following ordinary key within that window can report ALT. Zero-timeout
 * polls never wait, and bound protocol-only work to 8192 reader iterations.
 *
 * Polling requests SGR button/motion reports and queries pixel mode once
 * retained startup events and any already-started output have been drained.
 * Mouse coordinates are zero-based cells, or drawable pixels when pixel mode
 * is confirmed. Press/release/motion report buttons 1..3 (0 means no button);
 * vertical wheel events report signed steps. Unsupported extra buttons and
 * horizontal wheel reports are ignored. Reported prior mouse modes are restored
 * on close; modes with no query reply are reset. The caller must exclusively
 * own terminal I/O and mode changes throughout the session.
 *
 * Queue pressure applies backpressure to reads; valid input is not silently
 * dropped. Storage is bounded to 8192 queued bytes with boundary flags and
 * 128 parser bytes.
 * Oversized malformed control sequences and unsupported strings are discarded.
 * Local size changes are sampled at most 20 ms apart while waiting. Size events
 * with canvas_changed=0 report local tty requests, including unsupported ones
 * and changes blocked by output/feedback or a fixed canvas. A separate event
 * with canvas_changed=1 reports the committed geometry after its first complete
 * frame is written. Its fields describe that canvas. Multiple unseen changes
 * can coalesce. Complete queued canvas events precede transport errors too.
 * On disconnect, complete queued events are delivered before DISCONNECTED. */
SIXEL_SCREEN_API sixel_screen_result sixel_screen_poll_event(sixel_screen_session *session,
                                           int timeout_ms,
                                           sixel_screen_event *out);

/* Restore saved termios and undo modes enabled by the library, then release
 * library resources. Borrowed descriptors remain open. After return the app
 * may resume reading/writing; unread library-buffered input is discarded.
 * A partially sent control packet is cancelled where the terminal remains
 * writable. Cleanup waits at most 100 ms for that cancellation; IO_ERROR also
 * reports failed cancellation or restoration. session is invalid after return.
 * close(NULL) is a successful no-op. No other session call may follow close. */
SIXEL_SCREEN_API sixel_screen_result sixel_screen_close(sixel_screen_session *session);

#ifdef __cplusplus
}
#endif

#endif
