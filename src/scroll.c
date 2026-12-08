/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Dyne.org foundation
 * Designed, written and maintained by Denis Roio <jaromil@dyne.org>
 */
#include "session.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Original bounded search: hash each row of the damage box once, then inspect
 * at most 64 vertical offsets. Hash matches are only leads; verify every
 * chosen source row byte-for-byte before emitting any copy. Larger shifts
 * and unprofitable candidates safely use the ordinary RGB rectangle. */
static uint64_t row_hash(const unsigned char *row, size_t bytes)
{
    uint64_t hash = UINT64_C(14695981039346656037);
    size_t i;
    for (i = 0; i < bytes; ++i) {
        hash ^= row[i]; hash *= UINT64_C(1099511628211);
    }
    return hash;
}

void ss_scroll_packet(sixel_screen_session *s, const unsigned char *canvas,
    size_t x, size_t y, size_t width, size_t height, size_t ordinary_length,
    unsigned char **out, size_t *length)
{
    uint64_t *hashes = NULL, *old, *next;
    unsigned char *above = NULL, *below = NULL, *packet = NULL;
    size_t above_length = 0, below_length = 0, bytes = width * 3;
    size_t row, run, start, best_rows = 0, destination = 0, source = 0;
    size_t stride = s->caps.canvas_width * 3, total, bottom;
    int shift, limit = height > 32 ? 32 : (int)height - 1;
    char header[192];
    int n;
    *out = NULL; *length = 0;
    if (!(s->caps.features & SIXEL_SCREEN_SCROLL_COPY) || !s->rgb_started ||
        !s->rgb_previous || !s->ack_history_valid || !s->ack_reference_id ||
        s->ack_reference_id != s->written_frame_id || s->outstanding_count ||
        s->output_frame_id || height < 2) return;
    hashes = malloc(height * 2 * sizeof(*hashes));
    if (!hashes) return;
    old = hashes; next = hashes + height;
    for (row = 0; row < height; ++row) {
        size_t at = (y + row) * stride + x * 3;
        old[row] = row_hash(s->rgb_previous + at, bytes);
        next[row] = row_hash(canvas + at, bytes);
    }
    for (shift = -limit; shift <= limit; ++shift) {
        if (!shift) continue;
        run = start = 0;
        for (row = 0; row < height; ++row) {
            int from = (int)row + shift;
            if (from >= 0 && (size_t)from < height && next[row] == old[from]) {
                if (!run) start = row;
                if (++run > best_rows) {
                    best_rows = run; destination = start;
                    source = (size_t)((int)start + shift);
                }
            } else run = 0;
        }
    }
    if (!best_rows) goto done;
    for (row = 0; row < best_rows; ++row)
        if (memcmp(canvas + (y + destination + row) * stride + x * 3,
                   s->rgb_previous + (y + source + row) * stride + x * 3, bytes)) goto done;
    n = snprintf(header, sizeof(header), "\033[=1;%u;%zu;%zu;%zu;%zu;%zu;%zu;%zuv",
        s->ack_reference_id, x, y, width, height, destination, best_rows, source);
    if (n < 0 || (size_t)n >= sizeof(header)) goto done;
    if (destination && ss_rgb24_rectangle(s, canvas, x, y, width, destination,
                                         &above, &above_length) != SIXEL_SCREEN_OK) goto done;
    bottom = destination + best_rows;
    if (bottom < height && ss_rgb24_rectangle(s, canvas, x, y + bottom,
        width, height - bottom, &below, &below_length) != SIXEL_SCREEN_OK) goto done;
    /* Both candidates end with the identical frame marker, added later. Count
     * every copy/residual header, zlib/Base64 byte and ST in this comparison. */
    total = (size_t)n + above_length + below_length;
    if (total >= ordinary_length) goto done;
    packet = malloc(total);
    if (!packet) goto done;
    memcpy(packet, header, (size_t)n);
    if (above_length) memcpy(packet + n, above, above_length);
    if (below_length) memcpy(packet + n + above_length, below, below_length);
    *out = packet; *length = total;
done:
    free(hashes); free(above); free(below);
}
