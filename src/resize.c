/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Dyne.org foundation
 * Designed, written and maintained by Denis Roio <jaromil@dyne.org>
 */
#include "session.h"
#include <errno.h>
#include <stdio.h>
#include <sys/ioctl.h>

static int same_geometry(const sixel_screen_capabilities *a,
                         const sixel_screen_capabilities *b)
{
    return a->canvas_width == b->canvas_width && a->canvas_height == b->canvas_height &&
           a->columns == b->columns && a->rows == b->rows;
}

int ss_geometry_prefix(sixel_screen_session *s, char *bytes, size_t capacity)
{
    int n = snprintf(bytes, capacity, "%s\033[=1;%zu;%zu;%zu;%zut",
        s->caps.features & SIXEL_SCREEN_SCROLL_COPY ? "\033[=1w" : "",
        s->caps.canvas_width, s->caps.canvas_height, s->caps.columns, s->caps.rows);
    return n >= 0 && (size_t)n < capacity ? n : -1;
}

sixel_screen_result ss_resize_prepare(sixel_screen_session *s)
{
    struct winsize size;
    sixel_screen_capabilities target;
    if (!(s->caps.features & SIXEL_SCREEN_LIVE_RESIZE)) return SIXEL_SCREEN_OK;
    /* The pump calls this only after every owned packet/marker has finished.
     * Sampling here coalesces changes while an old-size suffix is blocked. */
    if (ioctl(s->input_fd, TIOCGWINSZ, &size) != 0)
        return errno == EIO || errno == ENXIO || errno == ENODEV ?
            SIXEL_SCREEN_DISCONNECTED : SIXEL_SCREEN_IO_ERROR;
    if (!size.ws_col || !size.ws_row || !size.ws_xpixel || !size.ws_ypixel ||
        size.ws_xpixel > SS_SOURCE_LIMIT || size.ws_ypixel > SS_SOURCE_LIMIT ||
        size.ws_xpixel % size.ws_col || size.ws_ypixel % size.ws_row)
        return SIXEL_SCREEN_OK; /* Report locally; retain the supported canvas. */
    target = (sixel_screen_capabilities){s->caps.features, size.ws_xpixel,
        size.ws_ypixel, size.ws_col, size.ws_row};
    if (same_geometry(&target, &s->caps)) return SIXEL_SCREEN_OK;
    ++s->stream_generation;
    ss_ack_invalidate_history(s);
    /* Old canvas IDs retain pacing slots until cumulative ACK or expiry.
     * Their generation cannot authorize new-canvas history. Repeated resizes
     * therefore coalesce behind the same two-frame window rather than bypass it. */
    s->repair_required = (s->caps.features & SIXEL_SCREEN_ACK) != 0;
    s->rgb_started = 0; s->geometry_started = 0;
    s->caps = target;
    if (s->latest_pixels) {
        s->pending_pixels = s->latest_pixels;
        s->pending_frame = s->latest_frame;
    }
    return SIXEL_SCREEN_OK;
}

sixel_screen_result ss_frame_written(sixel_screen_session *s)
{
    sixel_screen_result result = ss_ack_written(s);
    if (result != SIXEL_SCREEN_OK) return result;
    if (s->caps.features & SIXEL_SCREEN_LIVE_RESIZE) {
        if (!same_geometry(&s->visible_caps, &s->output_caps)) {
            s->visible_caps = s->output_caps;
            s->canvas_event_pending = 1;
        }
        s->geometry_started = 1;
    }
    s->output_is_frame = 0;
    return SIXEL_SCREEN_OK;
}
