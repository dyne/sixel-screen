/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Dyne.org foundation
 * Designed, written and maintained by Denis Roio <jaromil@dyne.org>
 */
/* Public-API capture producer. */
#include <sixel-screen.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv)
{
    enum { W = 96, H = 90 };
    unsigned char pixels[W * H * 3];
    sixel_screen_session *session;
    sixel_screen_capabilities caps;
    sixel_screen_frame frame = {pixels, W, H, W * 3, sizeof pixels};
    sixel_screen_options options;
    int step, x, y;
    if (argc != 2) return 2;
    options = (sixel_screen_options){atoi(argv[1]), atoi(argv[1]), 500};
    if (sixel_screen_open(&options, &session)) return 3;
    if (sixel_screen_get_capabilities(session, &caps)) return 4;
    printf("open %u\n", caps.features); fflush(stdout);
    while (scanf("%d", &step) == 1 && step >= 0) {
        if (step == 9) {
            sixel_screen_event event;
            sixel_screen_result result = sixel_screen_poll_event(session, 20, &event);
            if (result != SIXEL_SCREEN_OK && result != SIXEL_SCREEN_TIMEOUT) return 5;
        } else {
            for (y = 0; y < H; ++y) for (x = 0; x < W; ++x) {
                unsigned yy = (unsigned)(step == 2 ? (y + 10) % H : y);
                unsigned color = (x * 13 + yy * 7 + (x * yy) % 19) % 8;
                if (step == 1 && x == 25 && y == 21) color ^= 1;
                pixels[(y * W + x) * 3] = (color & 1) ? 255 : 0;
                pixels[(y * W + x) * 3 + 1] = (color & 2) ? 255 : 0;
                pixels[(y * W + x) * 3 + 2] = (color & 4) ? 255 : 0;
            }
            if (sixel_screen_present(session, &frame)) return 6;
        }
        puts("ready"); fflush(stdout);
    }
    if (sixel_screen_close(session)) return 7;
    return 0;
}
