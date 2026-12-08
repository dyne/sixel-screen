/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Dyne.org foundation
 * Designed, written and maintained by Denis Roio <jaromil@dyne.org>
 */
#include "sixel-screen.h"
#include "session.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv)
{
    sixel_screen_session *s;
    sixel_screen_capabilities caps;
    sixel_screen_options options;
    sixel_screen_frame frame;
    unsigned char *pixels;
    size_t width, height, stride, x, y;
    int step, stalled;
    if (argc != 5) return 1;
    options = (sixel_screen_options){atoi(argv[1]), atoi(argv[1]), 200};
    width = (size_t)atoi(argv[2]); height = (size_t)atoi(argv[3]);
    stalled = atoi(argv[4]);
    stride = width * 3 + 7;
    pixels = malloc(stride * height);
    if (!pixels) return 2;
    frame = (sixel_screen_frame){pixels, width, height, stride,
                                (height - 1) * stride + width * 3};
    if (sixel_screen_open(&options, &s) != SIXEL_SCREEN_OK) return 3;
    if (sixel_screen_get_capabilities(s, &caps) || caps.features != 1) return 4;
    puts("OPEN"); fflush(stdout);
    for (step = 0; step < 3; ++step) {
        sixel_screen_result result;
        if (getchar() == EOF) return 5;
        memset(pixels, 0x7d, stride * height);
        for (y = 0; y < height; ++y) for (x = 0; x < width; ++x) {
            unsigned char *p = pixels + y * stride + x * 3;
            if (stalled) {
                /* Deterministic data with a large compressed payload. */
                unsigned v = (unsigned)(y * width + x + 1);
                v ^= v << 13; v ^= v >> 17; v ^= v << 5;
                p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8);
                p[2] = (unsigned char)(v >> 16);
            } else {
                p[0] = (unsigned char)(17 + 53*x + 19*y);
                p[1] = (unsigned char)(33 + 7*x + 67*y);
                p[2] = (unsigned char)(251 - 23*x - 41*y);
            }
            if (step && x == width/2 && y == height/2) {
                p[0] = 123; p[1] = 45; p[2] = 67;
            }
        }
        result = sixel_screen_present(s, &frame);
        /* Destroy the app's bytes before a retained packet can finish. */
        memset(pixels, 0x11, stride * height);
        if (result != (stalled && step == 0 ? SIXEL_SCREEN_TIMEOUT : SIXEL_SCREEN_OK)) return 6;
        if (stalled && step == 0 && s->rgb_previous) return 7;
        printf("STEP %d %d\n", step, result); fflush(stdout);
    }
    free(pixels);
    if (sixel_screen_close(s) != SIXEL_SCREEN_OK) return 8;
    puts("CLOSE");
    return 0;
}
