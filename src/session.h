/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Dyne.org foundation
 * Designed, written and maintained by Denis Roio <jaromil@dyne.org>
 */
#ifndef SS_SESSION_INTERNAL_H
#define SS_SESSION_INTERNAL_H
#include "sixel-screen.h"
#include <termios.h>

enum { SS_TEXT, SS_ESCAPE, SS_CSI, SS_CSI_DISCARD, SS_STRING, SS_STRING_ESCAPE };
#define SS_ESCAPE_DELAY_MS 25
#define SS_ACK_WINDOW 2u
#define SS_ACK_TIMEOUT_MS 3000
#define SS_SOURCE_LIMIT 4096u

typedef struct ss_outstanding {
    unsigned id;
    int64_t written_at;
    uint64_t generation;
} ss_outstanding;

struct sixel_screen_session {
    int input_fd, output_fd;
    int input_flags, output_flags;
    int flags_saved, termios_saved;
    struct termios saved_termios;
    sixel_screen_capabilities caps;
    /* Render target may be ahead of the last complete on-wire canvas. */
    sixel_screen_capabilities visible_caps, output_caps;
    int geometry_started, canvas_event_pending, output_is_frame;
    uint64_t frame_sequence;
    unsigned char pending[8192];
    /* A removed protocol reply must not join an already-disambiguated Escape
     * key to a later ordinary key and invent an Alt modifier. */
    unsigned char standalone_escape[8192];
    size_t pending_length;
    /* Incremental terminal control reader; protocol strings are never text. */
    unsigned char sequence[128];
    size_t sequence_length;
    int reader_state, string_is_osc;
    int64_t escape_started;
    int opening, da, offered;
    unsigned offer, cell_width, cell_height;
    unsigned last_ack, last_nak;
    size_t local_columns, local_rows, local_width, local_height;
    int mouse_started, mouse_pixels;
    unsigned char mouse_initial[5];
    unsigned char mouse_initial_seen[5];
    int plain_started, plain_mode_changed, plain_mode_seen;
    unsigned plain_mode_initial;
    int plain_origin_reset;
    /* A usable plain reference exists only after a complete packet write.
     * Raw RGB canvas is bounded by the renderer's 4096-by-4096 limit. */
    unsigned char *plain_previous;
    unsigned char plain_palette[768];
    size_t plain_width, plain_height, plain_columns, plain_rows;
    size_t plain_cell_width, plain_cell_height;
    int plain_colors, plain_geometry_known, plain_geometry_uncertain;
    /* RGB24 references are owned and valid only after a complete packet.
     * Without live resize caps retains the startup canvas and cell grid. */
    unsigned char *rgb_previous;
    int rgb_started;
    /* Two completed numbered frames, at most one started packet (sharing
     * those two slots), and one replaceable owned source image <=48 MiB.
     * Packet suffixes are never replaced. History is useful only after ACK
     * of the latest completely written frame, and is invalidated on expiry. */
    ss_outstanding outstanding[SS_ACK_WINDOW];
    size_t outstanding_count;
    unsigned next_frame_id, output_frame_id, written_frame_id;
    int ack_history_valid;
    unsigned ack_reference_id;
    uint64_t stream_generation, output_generation;
    int repair_required, output_is_repair;
    /* With scroll or live resize selected, pending_pixels aliases this single
     * owned latest source. Retain it for repair without a new submission. */
    unsigned char *latest_pixels;
    sixel_screen_frame latest_frame;
    unsigned char *pending_pixels;
    sixel_screen_frame pending_frame;
    /* At most one owned packet. A timeout preserves its unsent suffix. */
    unsigned char *output;
    size_t output_length, output_offset;
    int output_sets_plain_mode;
    sixel_screen_result output_error;
};

int64_t ss_now_ms(void);
/* deadline == 0 performs one nonblocking readiness probe. */
sixel_screen_result ss_wait_fd(int fd, short events, int64_t deadline);
/* Read and route one byte. Leaves input queued in pending, and retains parser
 * state across calls. NO_MEMORY means queue pressure: drain pending first.
 * Complete replies stay internal, including unsolicited/late feedback. */
sixel_screen_result ss_session_read(sixel_screen_session *s, int64_t deadline);
sixel_screen_result ss_session_resolve_geometry(sixel_screen_session *s);
void ss_input_mode_reply(sixel_screen_session *s, unsigned mode, unsigned status);
sixel_screen_result ss_input_restore_modes(sixel_screen_session *s, int64_t deadline);
/* Finish an owned packet before accepting another. Each write_packet call
 * submits a NEW packet; after TIMEOUT use flush to finish its retained suffix.
 * I/O failure poisons the writer so another packet cannot splice the stream.
 * Call only on the owning application thread, just like public session calls. */
sixel_screen_result ss_session_flush(sixel_screen_session *s, int64_t deadline);
sixel_screen_result ss_session_write_packet(sixel_screen_session *s,
    const void *bytes, size_t length, int64_t deadline);
sixel_screen_result ss_rgb24_present(sixel_screen_session *s,
    const sixel_screen_frame *frame, int64_t deadline);
sixel_screen_result ss_present_now(sixel_screen_session *s,
    const sixel_screen_frame *frame, int64_t deadline);
/* Used by both encoders, only for the final pixel packet (not mode queries). */
sixel_screen_result ss_frame_write(sixel_screen_session *s,
    const void *bytes, size_t length, int64_t deadline);
sixel_screen_result ss_ack_written(sixel_screen_session *s);
void ss_ack_feedback(sixel_screen_session *s, unsigned id, int rejected);
void ss_ack_invalidate_history(sixel_screen_session *s);
sixel_screen_result ss_ack_pump(sixel_screen_session *s, int64_t deadline);
sixel_screen_result ss_rgb24_rectangle(sixel_screen_session *s,
    const unsigned char *canvas, size_t x, size_t y, size_t width, size_t height,
    unsigned char **out, size_t *length);
/* Optional smaller copy/residual packet. NULL means use the ordinary RGB
 * candidate; allocation/search failure also safely keeps that candidate. */
void ss_scroll_packet(sixel_screen_session *s, const unsigned char *canvas,
    size_t x, size_t y, size_t width, size_t height, size_t ordinary_length,
    unsigned char **out, size_t *length);
sixel_screen_result ss_resize_prepare(sixel_screen_session *s);
sixel_screen_result ss_frame_written(sixel_screen_session *s);
int ss_geometry_prefix(sixel_screen_session *s, char *bytes, size_t capacity);
#endif
