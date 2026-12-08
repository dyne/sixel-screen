/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Dyne.org foundation
 * Designed, written and maintained by Denis Roio <jaromil@dyne.org>
 */
#include "session.h"
#include "frame.h"
#include <sixel.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>

#define SS_CANVAS_LIMIT 4096u
#define SS_PACKET_LIMIT (128u * 1024u * 1024u)

typedef struct ss_encoded {
    unsigned char *bytes;
    size_t length, capacity;
    int failed;
} ss_encoded;

static int collect(char *bytes, int length, void *context)
{
    ss_encoded *packet = context;
    size_t needed, capacity;
    unsigned char *grown;
    if (packet->failed || length < 0 || (size_t)length > SS_PACKET_LIMIT - packet->length) {
        packet->failed = 1;
        return -1;
    }
    needed = packet->length + (size_t)length;
    if (needed > packet->capacity) {
        capacity = packet->capacity ? packet->capacity : 4096;
        while (capacity < needed) capacity *= 2;
        if (capacity > SS_PACKET_LIMIT) capacity = SS_PACKET_LIMIT;
        grown = realloc(packet->bytes, capacity);
        if (!grown) { packet->failed = 1; return -1; }
        packet->bytes = grown; packet->capacity = capacity;
    }
    memcpy(packet->bytes + packet->length, bytes, (size_t)length);
    packet->length = needed;
    return length;
}

/* Canonical register order prevents histogram order alone from invalidating
 * an otherwise identical adaptive palette. No palette compaction is allowed. */
static int compare_color(const void *a, const void *b)
{
    return memcmp(a, b, 3);
}

static sixel_screen_result encode_packet(sixel_screen_session *s, ss_encoded *packet,
    unsigned char *pixels, size_t width, size_t height,
    sixel_dither_t *dither, size_t row, size_t column, int patch)
{
    sixel_output_t *output = NULL;
    SIXELSTATUS status;
    char placement[64];
    char geometry[128];
    size_t encoding_start;
    int prefix;
    status = sixel_output_new(&output, collect, packet, NULL);
    if (SIXEL_FAILED(status)) return SIXEL_SCREEN_NO_MEMORY;
    sixel_output_set_palette_type(output, SIXEL_PALETTETYPE_RGB);
    if (!patch && (s->caps.features & SIXEL_SCREEN_LIVE_RESIZE) && !s->geometry_started) {
        int n = ss_geometry_prefix(s, geometry, sizeof(geometry));
        if (n < 0) { sixel_output_unref(output); return SIXEL_SCREEN_IO_ERROR; }
        collect(geometry, n, packet);
    }
    prefix = patch ? snprintf(placement, sizeof(placement), "\033[?80l\033[%zu;%zuH", row, column)
                   : snprintf(placement, sizeof(placement), "\033[?80h\033[H");
    collect(placement, prefix, packet);
    encoding_start = packet->length;
    status = sixel_encode(pixels, (int)width, (int)height, 3, dither, output);
    sixel_output_unref(output);
    if (SIXEL_FAILED(status) || packet->failed) return SIXEL_SCREEN_NO_MEMORY;
    /* libsixel 1.8.x can emit an empty first band for heights below six.
     * Normalize only DECGNL before any pixel data, retaining corrected streams. */
    if (height < 6) {
        size_t at = encoding_start;
        while (at < packet->length && packet->bytes[at] != 'q') ++at;
        for (++at; at < packet->length; ++at) {
            unsigned char byte = packet->bytes[at];
            if (byte == '-') {
                memmove(packet->bytes + at, packet->bytes + at + 1,
                        packet->length - at - 1);
                --packet->length;
                break;
            }
            if (byte >= '?' || byte == '!' || byte == 27) break;
        }
    }
    return SIXEL_SCREEN_OK;
}

/* Use exact reported PTY metrics; inferred fallback geometry never authorizes
 * cursor-relative patches. Sampling does not consume or suppress resize events. */
static int plain_geometry(sixel_screen_session *s, size_t *cell_width,
                          size_t *cell_height)
{
    struct winsize size = {0};
    int reported = 0;
    *cell_width = *cell_height = 0;
    if (s->caps.features & SIXEL_SCREEN_LIVE_RESIZE) {
        if (!s->caps.columns || !s->caps.rows ||
            s->caps.canvas_width % s->caps.columns || s->caps.canvas_height % s->caps.rows)
            return 0;
        *cell_width = s->caps.canvas_width / s->caps.columns;
        *cell_height = s->caps.canvas_height / s->caps.rows;
        return *cell_width != 0 && *cell_height != 0;
    }
    if (ioctl(s->input_fd, TIOCGWINSZ, &size) == 0) {
        int grid_changed = size.ws_col != s->caps.columns || size.ws_row != s->caps.rows;
        if (!size.ws_col || !size.ws_row) return 0;
        if (s->plain_width && s->plain_geometry_known &&
            (!size.ws_xpixel || !size.ws_ypixel)) s->plain_geometry_uncertain = 1;
        if (size.ws_col) s->caps.columns = size.ws_col;
        if (size.ws_row) s->caps.rows = size.ws_row;
        if (!(s->caps.features & SIXEL_SCREEN_RGB24) && size.ws_xpixel && size.ws_ypixel) {
            s->caps.canvas_width = size.ws_xpixel;
            s->caps.canvas_height = size.ws_ypixel;
            s->plain_geometry_uncertain = 0;
            reported = 1;
        } else if (!(s->caps.features & SIXEL_SCREEN_RGB24) && grid_changed) {
            size_t cw = s->cell_width ? s->cell_width :
                s->plain_cell_width ? s->plain_cell_width : 8;
            size_t ch = s->cell_height ? s->cell_height :
                s->plain_cell_height ? s->plain_cell_height : 16;
            if (s->caps.columns > SIZE_MAX / cw || s->caps.rows > SIZE_MAX / ch)
                return 0;
            s->caps.canvas_width = s->caps.columns * cw;
            s->caps.canvas_height = s->caps.rows * ch;
            s->plain_geometry_uncertain = 1;
        }
    } else return 0;
    if (!reported && !s->plain_geometry_uncertain && s->cell_width && s->cell_height &&
        s->caps.columns <= SS_CANVAS_LIMIT / s->cell_width &&
        s->caps.rows <= SS_CANVAS_LIMIT / s->cell_height &&
        s->caps.columns * s->cell_width == s->caps.canvas_width &&
        s->caps.rows * s->cell_height == s->caps.canvas_height)
        reported = 1;
    if (!reported || !s->caps.columns || !s->caps.rows ||
        s->caps.canvas_width % s->caps.columns || s->caps.canvas_height % s->caps.rows)
        return 0;
    *cell_width = s->caps.canvas_width / s->caps.columns;
    *cell_height = s->caps.canvas_height / s->caps.rows;
    if (*cell_width && *cell_height) {
        s->cell_width = (unsigned)*cell_width;
        s->cell_height = (unsigned)*cell_height;
    }
    return *cell_width != 0 && *cell_height != 0;
}

sixel_screen_result ss_present_now(sixel_screen_session *s,
    const sixel_screen_frame *frame, int64_t deadline)
{
    ss_frame_view view;
    ss_encoded full = {0}, patch = {0}, *packet = &full;
    unsigned char *canvas = NULL, *rectangle = NULL;
    unsigned char palette[768];
    sixel_dither_t *dither = NULL;
    SIXELSTATUS status;
    sixel_screen_result result;
    size_t width, height, copy_width, copy_height, x, y;
    size_t cell_width, cell_height, left, top, right = 0, bottom = 0;
    int known, same_geometry, colors;
    int64_t now;
    if (!s) return SIXEL_SCREEN_INVALID_ARGUMENT;
    result = ss_frame_view_init(frame, &view);
    if (result != SIXEL_SCREEN_OK) return result;
    if (s->caps.features & SIXEL_SCREEN_RGB24) return ss_rgb24_present(s, frame, deadline);
    known = plain_geometry(s, &cell_width, &cell_height);
    width = s->caps.canvas_width; height = s->caps.canvas_height;
    /* Observing a resize invalidates the displayed reference even if this
     * submission cannot allocate/encode the new canvas or rejects its bounds.
     * Returning later to the old dimensions must still repaint fully. */
    if (s->plain_previous && (s->plain_width != width || s->plain_height != height ||
        s->plain_columns != s->caps.columns || s->plain_rows != s->caps.rows ||
        s->plain_geometry_known != known || s->plain_cell_width != cell_width ||
        s->plain_cell_height != cell_height)) {
        free(s->plain_previous); s->plain_previous = NULL;
    }
    if (!width || !height || width > SS_CANVAS_LIMIT || height > SS_CANVAS_LIMIT)
        return SIXEL_SCREEN_UNSUPPORTED;
    now = ss_now_ms();
    if (now < 0) return SIXEL_SCREEN_IO_ERROR;
    result = ss_session_flush(s, deadline);
    if (result != SIXEL_SCREEN_OK) return result;
    /* Bounds above imply width*height*3 fits size_t even on 32-bit hosts. */
    canvas = calloc(width * height, 3);
    if (!canvas) return SIXEL_SCREEN_NO_MEMORY;
    copy_width = view.width < width ? view.width : width;
    copy_height = view.height < height ? view.height : height;
    for (y = 0; y < copy_height; ++y)
        memcpy(canvas + y * width * 3, view.pixels + y * view.stride, copy_width * 3);
    same_geometry = s->plain_previous && s->plain_width == width &&
        s->plain_height == height && s->plain_columns == s->caps.columns &&
        s->plain_rows == s->caps.rows && s->plain_geometry_known == known &&
        s->plain_cell_width == cell_width && s->plain_cell_height == cell_height;
    if (same_geometry && !memcmp(canvas, s->plain_previous, width * height * 3)) {
        free(canvas);
        return SIXEL_SCREEN_OK;
    }
    result = SIXEL_SCREEN_NO_MEMORY;
    status = sixel_dither_new(&dither, 256, NULL);
    if (SIXEL_FAILED(status)) goto done;
    status = sixel_dither_initialize(dither, canvas, (int)width, (int)height,
        SIXEL_PIXELFORMAT_RGB888, SIXEL_LARGE_NORM, SIXEL_REP_CENTER_BOX, SIXEL_QUALITY_HIGH);
    if (SIXEL_FAILED(status)) goto done;
    colors = sixel_dither_get_num_of_palette_colors(dither);
    if (colors < 1 || colors > 256) goto done;
    memcpy(palette, sixel_dither_get_palette(dither), (size_t)colors * 3);
    qsort(palette, (size_t)colors, 3, compare_color);
    sixel_dither_set_palette(dither, palette);
    sixel_dither_set_optimize_palette(dither, 0);
    sixel_dither_set_diffusion_type(dither, SIXEL_DIFFUSE_NONE);
    result = encode_packet(s, &full, canvas, width, height, dither, 1, 1, 0);
    if (result != SIXEL_SCREEN_OK) goto done;
    /* CUP addresses viewport cells only with DEC origin mode reset. */
    if (same_geometry && known && s->plain_origin_reset && colors == s->plain_colors &&
        !memcmp(palette, s->plain_palette, (size_t)colors * 3)) {
        left = width; top = height;
        for (y = 0; y < height; ++y) for (x = 0; x < width; ++x) {
            size_t offset = (y * width + x) * 3;
            if (!memcmp(canvas + offset, s->plain_previous + offset, 3)) continue;
            if (x < left) left = x;
            if (y < top) top = y;
            if (x + 1 > right) right = x + 1;
            if (y + 1 > bottom) bottom = y + 1;
        }
        left -= left % cell_width;
        top -= top % cell_height;
        right = ((right + cell_width - 1) / cell_width) * cell_width;
        bottom = ((bottom + cell_height - 1) / cell_height) * cell_height;
        /* Cover complete sixel bands and leave a spare text row. Otherwise
         * the receiver can clear unpainted band padding or scroll its viewport. */
        while ((bottom - top) % 6 && bottom < height) bottom += cell_height;
        if (right <= width && bottom + cell_height <= height) {
            size_t patch_width = right - left, patch_height = bottom - top;
            rectangle = malloc(patch_width * patch_height * 3);
            if (rectangle) {
                for (y = 0; y < patch_height; ++y)
                    memcpy(rectangle + y * patch_width * 3,
                           canvas + ((top + y) * width + left) * 3, patch_width * 3);
                result = encode_packet(s, &patch, rectangle, patch_width, patch_height,
                    dither, top / cell_height + 1, left / cell_width + 1, 1);
                /* Allocation/encoding failure retains the already valid full
                 * candidate. Only a strictly smaller complete patch is used. */
                if (result == SIXEL_SCREEN_OK && patch.length < full.length) packet = &patch;
            }
        }
    }
    if (!s->plain_started) {
        static const char query[] = "\033[?6$p\033[?80$p";
        result = ss_session_write_packet(s, query, sizeof(query) - 1, deadline);
        if (result != SIXEL_SCREEN_OK) goto done;
        s->plain_started = 1;
        now = ss_now_ms();
        if (now < 0) { result = SIXEL_SCREEN_IO_ERROR; goto done; }
        while (!s->plain_mode_seen) {
            result = ss_session_read(s, now + 25 < deadline ? now + 25 : deadline);
            if (result == SIXEL_SCREEN_TIMEOUT) break;
            if (result != SIXEL_SCREEN_OK) goto done;
        }
    }
    result = ss_frame_write(s, packet->bytes, packet->length, deadline);
    if (result == SIXEL_SCREEN_OK || s->output_offset) s->plain_mode_changed = 1;
    if (s->output_length) s->output_sets_plain_mode = 1;
    /* A timed-out packet may later finish from poll_event, but must never
     * become a patch reference implicitly. The next submission repairs fully. */
    free(s->plain_previous); s->plain_previous = NULL;
    if (result == SIXEL_SCREEN_OK) {
        s->plain_previous = canvas; canvas = NULL;
        s->plain_width = width; s->plain_height = height;
        s->plain_columns = s->caps.columns; s->plain_rows = s->caps.rows;
        s->plain_cell_width = cell_width; s->plain_cell_height = cell_height;
        s->plain_geometry_known = known;
        s->plain_colors = colors;
        memcpy(s->plain_palette, palette, (size_t)colors * 3);
    }
done:
    if (dither) sixel_dither_unref(dither);
    free(full.bytes); free(patch.bytes); free(rectangle); free(canvas);
    return result;
}
