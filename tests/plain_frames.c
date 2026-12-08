/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Dyne.org foundation
 * Designed, written and maintained by Denis Roio <jaromil@dyne.org>
 */
#include "sixel-screen.h"
#include "session.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int deferred_mode_state(void)
{
    int descriptors[2];
    char bytes[8];
    sixel_screen_session pending = {0};
    if (pipe(descriptors)) return 0;
    pending.output_fd = descriptors[1];
    pending.output = malloc(6);
    if (!pending.output) return 0;
    memcpy(pending.output, "\033[?80h", 6);
    pending.output_length = 6;
    pending.output_sets_plain_mode = 1;
    /* A queued but never-written mode packet owns no changed terminal state. */
    if (ss_session_flush(&pending, ss_now_ms() - 1) != SIXEL_SCREEN_TIMEOUT ||
        pending.plain_mode_changed || pending.output_offset) return 0;
    /* Deferred writing (including from poll_event) transfers that ownership. */
    if (ss_session_flush(&pending, ss_now_ms() + 100) != SIXEL_SCREEN_OK ||
        !pending.plain_mode_changed || pending.output_sets_plain_mode ||
        read(descriptors[0], bytes, 6) != 6 || memcmp(bytes, "\033[?80h", 6)) return 0;
    pending.plain_mode_changed = 0;
    if (ss_session_write_packet(&pending, "\033[?80$p", 7, ss_now_ms() + 100) != SIXEL_SCREEN_OK ||
        pending.plain_mode_changed) return 0;
    close(descriptors[0]); close(descriptors[1]);
    return 1;
}

int main(int argc, char **argv)
{
    static const unsigned char colors[8][3] = {
        {255,0,0}, {0,255,0}, {0,0,255}, {255,255,0},
        {255,0,255}, {0,255,255}, {255,255,255}, {0,0,0}};
    sixel_screen_session *session;
    sixel_screen_options options;
    sixel_screen_frame frame;
    size_t x, y, width, height, stride;
    unsigned char *pixels;
    sixel_screen_result expected;
    int i, query_only, stalled;
    if (argc != 5 && argc != 6) return 1;
    if (!deferred_mode_state()) return 7;
    options = (sixel_screen_options){atoi(argv[1]), atoi(argv[1]), 200};
    width = (size_t)atoi(argv[2]); height = (size_t)atoi(argv[3]);
    expected = (sixel_screen_result)atoi(argv[4]);
    query_only = argc == 6 && strcmp(argv[5], "query-only") == 0;
    stalled = argc == 6 && strcmp(argv[5], "stalled") == 0;
    stride = width * 3 + 7;
    pixels = malloc(stride * height);
    if (!pixels) return 2;
    frame = (sixel_screen_frame){pixels, width, height, stride,
                                (height - 1) * stride + width * 3};
    if (sixel_screen_open(&options, &session) != SIXEL_SCREEN_OK) return 3;
    if (sixel_screen_present(session, NULL) != SIXEL_SCREEN_INVALID_ARGUMENT) return 4;
    if (query_only) session->pending_length = sizeof(session->pending);
    for (i = 0; i < (query_only ? 1 : 2); ++i) {
        sixel_screen_result result;
        memset(pixels, 0x7d, stride * height);
        for (y = 0; y < height; ++y)
            for (x = 0; x < width; ++x)
                memcpy(pixels + y * stride + x * 3, colors[(x + 3*y + i) % 8], 3);
        result = sixel_screen_present(session, &frame);
        if (result != (stalled && i == 0 ? SIXEL_SCREEN_TIMEOUT : expected)) return 5;
        memset(pixels, 0x11, stride * height); /* reusable on every return */
        if (stalled && i == 0) { puts("first packet timed out"); fflush(stdout); }
    }
    free(pixels);
    if (sixel_screen_close(session) != SIXEL_SCREEN_OK) return 6;
    puts("submissions complete");
    return 0;
}
