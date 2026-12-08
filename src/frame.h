/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Dyne.org foundation
 * Designed, written and maintained by Denis Roio <jaromil@dyne.org>
 */
#ifndef SIXEL_SCREEN_FRAME_INTERNAL_H
#define SIXEL_SCREEN_FRAME_INTERNAL_H

#include "sixel-screen.h"

/* Borrowed view; valid only while the original allocation remains readable.
 * Validation reads metadata only, never pixels. This is not a public ABI. */
typedef struct ss_frame_view {
    const unsigned char *pixels;
    size_t width;
    size_t height;
    size_t stride;
    size_t row_bytes;
    size_t required_bytes;
} ss_frame_view;

/* out must not overlap frame. Failure clears *out when out is non-NULL. */
sixel_screen_result ss_frame_view_init(const sixel_screen_frame *frame,
                                      ss_frame_view *out);

#endif
