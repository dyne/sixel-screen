/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Dyne.org foundation
 * Designed, written and maintained by Denis Roio <jaromil@dyne.org>
 */
#include "session.h"
#include "frame.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#define SS_RGB_LIMIT 4096u

/* Original implementation of SIXEL+ v1 RGB24, from the wire specification.
 * One complete geometry/rectangle packet goes through the owned writer. */
sixel_screen_result ss_rgb24_rectangle(sixel_screen_session *s,
    const unsigned char *canvas, size_t x, size_t y, size_t width, size_t height,
    unsigned char **out, size_t *length)
{
    static const char alphabet[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    unsigned char *raw = NULL, *compressed = NULL, *packet = NULL;
    size_t raw_length, limit, encoded_length, at, i, row;
    uLongf compressed_length;
    char header[192];
    int prefix = 0, n, zresult;
    sixel_screen_result result = SIXEL_SCREEN_NO_MEMORY;
    if (!width || !height || width > SS_RGB_LIMIT || height > SS_RGB_LIMIT ||
        x > s->caps.canvas_width || width > s->caps.canvas_width - x ||
        y > s->caps.canvas_height || height > s->caps.canvas_height - y)
        return SIXEL_SCREEN_INVALID_ARGUMENT;
    /* Each axis is <=4096, so these calculations fit even 32-bit size_t/uLong. */
    raw_length = width * height * 3;
    limit = raw_length + raw_length / 4 + 128;
    compressed_length = compressBound((uLong)raw_length);
    raw = malloc(raw_length);
    compressed = malloc((size_t)compressed_length);
    if (!raw || !compressed) goto done;
    for (row = 0; row < height; ++row)
        memcpy(raw + row * width * 3,
            canvas + ((y + row) * s->caps.canvas_width + x) * 3, width * 3);
    zresult = compress2(compressed, &compressed_length, raw, (uLong)raw_length,
                        Z_BEST_SPEED);
    if (zresult != Z_OK) {
        result = zresult == Z_MEM_ERROR ? SIXEL_SCREEN_NO_MEMORY : SIXEL_SCREEN_IO_ERROR;
        goto done;
    }
    if (!compressed_length || compressed_length > limit) {
        result = SIXEL_SCREEN_UNSUPPORTED; goto done;
    }
    if (!s->rgb_started) {
        prefix = ss_geometry_prefix(s, header, sizeof(header));
        if (prefix < 0 || (size_t)prefix >= sizeof(header)) goto done;
    }
    n = snprintf(header + prefix, sizeof(header) - (size_t)prefix,
        "\033P=1;%zu;%zu;%zu;%zu;%lur", x, y, width, height,
        (unsigned long)compressed_length);
    if (n < 0 || (size_t)n >= sizeof(header) - (size_t)prefix) goto done;
    prefix += n;
    encoded_length = ((size_t)compressed_length * 4 + 2) / 3;
    packet = malloc((size_t)prefix + encoded_length + 2);
    if (!packet) goto done;
    memcpy(packet, header, (size_t)prefix);
    at = (size_t)prefix;
    for (i = 0; i < (size_t)compressed_length; i += 3) {
        size_t remaining = (size_t)compressed_length - i;
        unsigned value = (unsigned)compressed[i] << 16;
        if (remaining > 1) value |= (unsigned)compressed[i+1] << 8;
        if (remaining > 2) value |= compressed[i+2];
        packet[at++] = (unsigned char)alphabet[value >> 18];
        packet[at++] = (unsigned char)alphabet[(value >> 12) & 63];
        if (remaining > 1) packet[at++] = (unsigned char)alphabet[(value >> 6) & 63];
        if (remaining > 2) packet[at++] = (unsigned char)alphabet[value & 63];
    }
    packet[at++] = '\033'; packet[at++] = '\\';
    *out = packet; *length = at; packet = NULL;
    result = SIXEL_SCREEN_OK;
done:
    free(raw); free(compressed); free(packet);
    return result;
}

sixel_screen_result ss_rgb24_present(sixel_screen_session *s,
    const sixel_screen_frame *frame, int64_t deadline)
{
    ss_frame_view view;
    sixel_screen_result result;
    unsigned char *canvas = NULL, *packet = NULL, *copy = NULL;
    size_t width = s->caps.canvas_width, height = s->caps.canvas_height;
    size_t copy_width, copy_height, x, y, left, top, right = 0, bottom = 0;
    size_t packet_length, copy_length = 0;
    result = ss_frame_view_init(frame, &view);
    if (result != SIXEL_SCREEN_OK) return result;
    if (!width || !height || width > SS_RGB_LIMIT || height > SS_RGB_LIMIT)
        return SIXEL_SCREEN_UNSUPPORTED;
    result = ss_session_flush(s, deadline);
    if (result != SIXEL_SCREEN_OK) return result;
    canvas = calloc(width * height, 3);
    if (!canvas) return SIXEL_SCREEN_NO_MEMORY;
    copy_width = view.width < width ? view.width : width;
    copy_height = view.height < height ? view.height : height;
    for (y = 0; y < copy_height; ++y)
        memcpy(canvas + y * width * 3, view.pixels + y * view.stride, copy_width * 3);
    left = top = 0; right = width; bottom = height;
    if (s->rgb_previous) {
        left = width; top = height; right = bottom = 0;
        for (y = 0; y < height; ++y) for (x = 0; x < width; ++x) {
            size_t offset = (y * width + x) * 3;
            if (!memcmp(canvas + offset, s->rgb_previous + offset, 3)) continue;
            if (x < left) left = x;
            if (y < top) top = y;
            if (x + 1 > right) right = x + 1;
            if (y + 1 > bottom) bottom = y + 1;
        }
        if (!right) { free(canvas); return SIXEL_SCREEN_OK; }
    }
    result = ss_rgb24_rectangle(s, canvas, left, top, right-left, bottom-top,
                              &packet, &packet_length);
    if (result != SIXEL_SCREEN_OK) goto done;
    ss_scroll_packet(s, canvas, left, top, right-left, bottom-top,
                     packet_length, &copy, &copy_length);
    if (copy) { free(packet); packet = copy; packet_length = copy_length; }
    result = ss_frame_write(s, packet, packet_length, deadline);
    /* Deferred completion may run from poll_event. It never implicitly makes
     * a timed-out image a reference; the next submission starts a full canvas. */
    free(s->rgb_previous); s->rgb_previous = NULL;
    s->rgb_started = 0;
    if (result == SIXEL_SCREEN_OK) {
        s->rgb_previous = canvas; canvas = NULL;
        s->rgb_started = 1;
    }
done:
    free(canvas); free(packet);
    return result;
}
