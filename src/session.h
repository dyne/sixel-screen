/* SPDX-License-Identifier: MIT */
#ifndef SS_SESSION_INTERNAL_H
#define SS_SESSION_INTERNAL_H
#include "sixel-screen.h"
#include <termios.h>

enum { SS_TEXT, SS_ESCAPE, SS_CSI, SS_CSI_DISCARD, SS_STRING, SS_STRING_ESCAPE };
#define SS_ESCAPE_DELAY_MS 25

struct sixel_screen_session {
    int input_fd, output_fd;
    int input_flags, output_flags;
    int flags_saved, termios_saved;
    struct termios saved_termios;
    sixel_screen_capabilities caps;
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
    /* A usable plain reference exists only after a complete packet write.
     * Raw RGB canvas is bounded by the renderer's 4096-by-4096 limit. */
    unsigned char *plain_previous;
    unsigned char plain_palette[768];
    size_t plain_width, plain_height, plain_columns, plain_rows;
    size_t plain_cell_width, plain_cell_height;
    int plain_colors, plain_geometry_known, plain_geometry_uncertain;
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
#endif
