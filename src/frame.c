/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Dyne.org foundation
 * Designed, written and maintained by Denis Roio <jaromil@dyne.org>
 */
#include "frame.h"

sixel_screen_result ss_frame_view_init(const sixel_screen_frame *frame,
                                      ss_frame_view *out)
{
    size_t row_bytes, last_row;
    if (out == NULL)
        return SIXEL_SCREEN_INVALID_ARGUMENT;
    *out = (ss_frame_view){0};
    if (frame == NULL || frame->pixels == NULL ||
        frame->width == 0 || frame->height == 0 ||
        frame->width > SIZE_MAX / 3)
        return SIXEL_SCREEN_INVALID_ARGUMENT;
    row_bytes = frame->width * 3;
    if (frame->stride < row_bytes ||
        frame->height - 1 > (SIZE_MAX - row_bytes) / frame->stride)
        return SIXEL_SCREEN_INVALID_ARGUMENT;
    last_row = (frame->height - 1) * frame->stride;
    if (last_row + row_bytes > frame->length)
        return SIXEL_SCREEN_INVALID_ARGUMENT;
    *out = (ss_frame_view){frame->pixels, frame->width, frame->height,
                           frame->stride, row_bytes, last_row + row_bytes};
    return SIXEL_SCREEN_OK;
}
