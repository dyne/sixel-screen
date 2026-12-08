/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Dyne.org foundation
 * Designed, written and maintained by Denis Roio <jaromil@dyne.org>
 */
#include "session.h"
#include "frame.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Only the separately compiled clock fixture substitutes the ACK clock.
 * Production waits and packet deadlines always use CLOCK_MONOTONIC. */
static int64_t ack_now(void)
{
#ifdef SS_TEST_ACK_CLOCK
    extern int64_t ss_test_ack_now_ms(void);
    return ss_test_ack_now_ms();
#else
    return ss_now_ms();
#endif
}

void ss_ack_invalidate_history(sixel_screen_session *s)
{
    free(s->plain_previous); s->plain_previous = NULL;
    free(s->rgb_previous); s->rgb_previous = NULL;
    s->ack_history_valid = 0;
    s->ack_reference_id = 0;
}

static void retire(sixel_screen_session *s, size_t count)
{
    s->outstanding_count -= count;
    memmove(s->outstanding, s->outstanding + count,
            s->outstanding_count * sizeof(s->outstanding[0]));
}

static void expire(sixel_screen_session *s, int64_t now)
{
    size_t count = 0;
    while (count < s->outstanding_count &&
           now >= s->outstanding[count].written_at &&
           now - s->outstanding[count].written_at >= SS_ACK_TIMEOUT_MS) ++count;
    if (count) {
        /* Missing feedback can mean failed decoding. Later damage must repair
         * fully even if the timed-out packet was completely written. */
        ss_ack_invalidate_history(s);
        retire(s, count);
    }
}

sixel_screen_result ss_ack_written(sixel_screen_session *s)
{
    int64_t now;
    if (!s->output_frame_id) return SIXEL_SCREEN_OK;
    now = ack_now();
    if (now < 0 || s->outstanding_count >= SS_ACK_WINDOW)
        return SIXEL_SCREEN_IO_ERROR;
    s->outstanding[s->outstanding_count++] =
        (ss_outstanding){s->output_frame_id, now, s->output_generation};
    s->written_frame_id = s->output_frame_id;
    s->output_frame_id = 0;
    s->ack_history_valid = 0;
    s->ack_reference_id = 0;
    if (s->output_generation == s->stream_generation && s->output_is_repair)
        s->repair_required = 0;
    s->output_is_repair = 0;
    return SIXEL_SCREEN_OK;
}

void ss_ack_feedback(sixel_screen_session *s, unsigned id, int rejected)
{
    size_t i;
    int64_t now;
    if (!(s->caps.features & SIXEL_SCREEN_ACK)) return;
    now = ack_now();
    if (now < 0) return;
    expire(s, now);
    /* Non-scroll streams have no NAK. Keep it internal without allowing it
     * to acknowledge a frame or release a pacing slot. */
    if (rejected && !(s->caps.features & SIXEL_SCREEN_SCROLL_COPY)) return;
    for (i = 0; i < s->outstanding_count; ++i) {
        if (s->outstanding[i].id != id) continue;
        if (rejected) {
            if (s->outstanding[i].generation == s->stream_generation) {
                /* Fence every already-started/queued old frame. Its bytes
                 * still finish, but delayed ACKs cannot restore that history. */
                ++s->stream_generation;
                ss_ack_invalidate_history(s);
                s->repair_required = 1;
                if (s->latest_pixels) {
                    s->pending_pixels = s->latest_pixels;
                    s->pending_frame = s->latest_frame;
                }
            }
        } else if (s->outstanding[i].generation == s->stream_generation &&
                   id == s->written_frame_id && !s->repair_required) {
            s->ack_history_valid = 1;
            s->ack_reference_id = id;
        }
        retire(s, i + 1); /* Valid feedback is cumulative through this ID. */
        return;
    }
    /* Duplicate, unsolicited, expired and not-yet-completely-written IDs do
     * not change pacing or history. Numeric comparisons would break at wrap. */
}

sixel_screen_result ss_frame_write(sixel_screen_session *s,
    const void *bytes, size_t length, int64_t deadline)
{
    sixel_screen_result result;
    unsigned id;
    char marker[24];
    int marker_length = 0;
    result = ss_session_flush(s, deadline);
    if (result != SIXEL_SCREEN_OK) return result;
    id = 0;
    if (s->caps.features & SIXEL_SCREEN_ACK) {
        if (s->outstanding_count >= SS_ACK_WINDOW) return SIXEL_SCREEN_TIMEOUT;
        id = s->next_frame_id ? s->next_frame_id : 1;
        marker_length = snprintf(marker, sizeof(marker), "\033[=%un", id);
    }
    if (length > SIZE_MAX - (size_t)marker_length) return SIXEL_SCREEN_NO_MEMORY;
    s->output = malloc(length + (size_t)marker_length);
    if (!s->output) return SIXEL_SCREEN_NO_MEMORY;
    memcpy(s->output, bytes, length);
    if (marker_length) memcpy(s->output + length, marker, (size_t)marker_length);
    s->output_length = length + (size_t)marker_length;
    s->output_frame_id = id;
    s->output_generation = s->stream_generation;
    s->output_is_repair = s->repair_required;
    s->output_caps = s->caps;
    s->output_is_frame = 1;
    ++s->frame_sequence;
    if (id) s->next_frame_id = id == 999999 ? 1 : id + 1;
    return ss_session_flush(s, deadline);
}

sixel_screen_result ss_ack_pump(sixel_screen_session *s, int64_t deadline)
{
    sixel_screen_result result;
    uint64_t before;
    int64_t now;
    if (!(s->caps.features & (SIXEL_SCREEN_ACK | SIXEL_SCREEN_LIVE_RESIZE)))
        return SIXEL_SCREEN_OK;
    /* Complete any owned suffix before considering pending pixels. The ACK
     * clock starts in ss_ack_written only after the marker is fully sent. */
    result = ss_session_flush(s, deadline);
    if (result != SIXEL_SCREEN_OK) return result;
    result = ss_resize_prepare(s);
    if (result != SIXEL_SCREEN_OK) return result;
    if (s->caps.features & SIXEL_SCREEN_ACK) {
        now = ack_now();
        if (now < 0) return SIXEL_SCREEN_IO_ERROR;
        expire(s, now);
    }
    if (!s->pending_pixels || ((s->caps.features & SIXEL_SCREEN_ACK) &&
        s->outstanding_count >= SS_ACK_WINDOW))
        return SIXEL_SCREEN_OK;
    if ((s->caps.features & SIXEL_SCREEN_ACK) && !s->ack_history_valid)
        ss_ack_invalidate_history(s);
    before = s->frame_sequence;
    result = ss_present_now(s, &s->pending_frame, deadline);
    /* A timed-out mode query has not consumed the pending image. A started
     * frame owns its encoded bytes and never borrows the pending source. */
    if (result == SIXEL_SCREEN_OK || s->frame_sequence != before) {
        if (s->pending_pixels != s->latest_pixels) free(s->pending_pixels);
        s->pending_pixels = NULL;
        memset(&s->pending_frame, 0, sizeof(s->pending_frame));
    }
    return result;
}

sixel_screen_result sixel_screen_present(sixel_screen_session *s,
                                        const sixel_screen_frame *frame)
{
    ss_frame_view view;
    sixel_screen_result result;
    unsigned char *pixels;
    size_t width, height, y, budget = 8192;
    int64_t now;
    if (!s) return SIXEL_SCREEN_INVALID_ARGUMENT;
    result = ss_frame_view_init(frame, &view);
    if (result != SIXEL_SCREEN_OK) return result;
    now = ss_now_ms();
    if (now < 0) return SIXEL_SCREEN_IO_ERROR;
    if (!(s->caps.features & (SIXEL_SCREEN_ACK | SIXEL_SCREEN_LIVE_RESIZE)))
        return ss_present_now(s, frame, now + 1000);
    /* Preserve source through the global drawable cap, not just today's
     * canvas. This bounds queue memory while retaining pixels for later growth. */
    width = view.width < SS_SOURCE_LIMIT ? view.width : SS_SOURCE_LIMIT;
    height = view.height < SS_SOURCE_LIMIT ? view.height : SS_SOURCE_LIMIT;
    pixels = malloc(width * height * 3);
    if (!pixels) return SIXEL_SCREEN_NO_MEMORY;
    for (y = 0; y < height; ++y)
        memcpy(pixels + y * width * 3, view.pixels + y * view.stride, width * 3);
    if (s->caps.features & (SIXEL_SCREEN_SCROLL_COPY | SIXEL_SCREEN_LIVE_RESIZE)) {
        free(s->latest_pixels);
        s->latest_pixels = pixels;
        s->latest_frame = (sixel_screen_frame){pixels, width, height, width * 3,
                                             width * height * 3};
    } else free(s->pending_pixels);
    s->pending_pixels = pixels;
    s->pending_frame = (sixel_screen_frame){pixels, width, height, width * 3,
                                          width * height * 3};
    /* Process each reply in arrival order, preserving application bytes. Queue
     * pressure stops reading until poll_event drains input; it never drops it. */
    while (budget--) {
        result = ss_session_read(s, 0);
        if (result == SIXEL_SCREEN_TIMEOUT || result == SIXEL_SCREEN_NO_MEMORY) break;
        if (result != SIXEL_SCREEN_OK) return result;
    }
    if (s->output_length) {
        result = ss_ack_pump(s, 0);
        return result == SIXEL_SCREEN_TIMEOUT ? SIXEL_SCREEN_OK : result;
    }
    return ss_ack_pump(s, now + 1000);
}
