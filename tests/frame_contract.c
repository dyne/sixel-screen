/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Dyne.org foundation
 * Designed, written and maintained by Denis Roio <jaromil@dyne.org>
 */
#include "frame.h"
#include <stdio.h>

#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "line %d: %s\n", __LINE__, #condition); \
        return 1; \
    } \
} while (0)

static int rejects(sixel_screen_frame frame)
{
    ss_frame_view view = {frame.pixels, 1, 1, 3, 3, 3};
    CHECK(ss_frame_view_init(&frame, &view) == SIXEL_SCREEN_INVALID_ARGUMENT);
    CHECK(view.pixels == NULL && view.required_bytes == 0);
    return 0;
}

int main(void)
{
    /* Two RGB pixels per row; the last row has no trailing padding. */
    unsigned char pixels[14] = {255,0,0, 0,255,0, 99,99,
                               0,0,255, 255,255,255};
    sixel_screen_frame frame = {pixels, 2, 2, 8, sizeof pixels};
    ss_frame_view view;
    CHECK(ss_frame_view_init(&frame, &view) == SIXEL_SCREEN_OK);
    CHECK(view.pixels == pixels && view.width == 2 && view.height == 2);
    CHECK(view.stride == 8 && view.row_bytes == 6 && view.required_bytes == 14);
    CHECK(view.pixels[view.stride + 2] == 255);
    CHECK(view.pixels[view.stride + 3] == 255);
    frame.length = 13;
    CHECK(rejects(frame) == 0); /* Truncated final pixel. */
    frame.length = sizeof pixels;
    frame.stride = 5;
    CHECK(rejects(frame) == 0);
    frame.stride = 0;
    CHECK(rejects(frame) == 0);
    frame.stride = 8;
    frame.width = 0;
    CHECK(rejects(frame) == 0);
    frame.width = 2;
    frame.height = 0;
    CHECK(rejects(frame) == 0);
    frame.height = 2;
    frame.pixels = NULL;
    CHECK(rejects(frame) == 0);
    frame.pixels = pixels;
    frame.width = SIZE_MAX / 3 + 1;
    frame.length = SIZE_MAX;
    CHECK(rejects(frame) == 0); /* width*3 overflow. */
    frame.width = 1;
    frame.stride = SIZE_MAX / 2 + 1;
    frame.height = 3;
    CHECK(rejects(frame) == 0); /* Row-offset multiplication overflow. */
    frame.height = 2;
    frame.stride = SIZE_MAX - 1;
    CHECK(rejects(frame) == 0); /* Last-row end addition overflow. */
    frame.height = 1;
    frame.length = 3;
    CHECK(ss_frame_view_init(&frame, &view) == SIXEL_SCREEN_OK);
    CHECK(view.required_bytes == 3); /* Huge stride unused for one row. */
    CHECK(ss_frame_view_init(NULL, &view) == SIXEL_SCREEN_INVALID_ARGUMENT);
    CHECK(view.pixels == NULL);
    CHECK(ss_frame_view_init(&frame, NULL) == SIXEL_SCREEN_INVALID_ARGUMENT);
    return 0;
}
