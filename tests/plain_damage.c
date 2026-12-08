/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Dyne.org foundation
 * Designed, written and maintained by Denis Roio <jaromil@dyne.org>
 */
#include "session.h"
#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static const unsigned char colors[8][3] = {
    {255,0,0}, {0,255,0}, {0,0,255}, {255,255,0},
    {255,0,255}, {0,255,255}, {255,255,255}, {0,0,0}};

int main(int argc, char **argv)
{
    enum { WIDTH = 96, HEIGHT = 90, STRIDE = WIDTH * 3 + 7 };
    unsigned char pixels[HEIGHT * STRIDE], supplied[HEIGHT * STRIDE];
    sixel_screen_options options;
    sixel_screen_session *s;
    sixel_screen_frame frame = {supplied, WIDTH, HEIGHT, STRIDE, sizeof(supplied)};
    size_t x, y;
    int command, baseline;
    if (argc != 3) return 1;
    baseline = atoi(argv[2]);
    options = (sixel_screen_options){atoi(argv[1]), atoi(argv[1]), 200};
    memset(pixels, 0x7d, sizeof(pixels));
    for (y = 0; y < HEIGHT; ++y) for (x = 0; x < WIDTH; ++x)
        memcpy(pixels + y * STRIDE + x * 3, colors[(x*13 + y*7 + (x*y)%19)%8], 3);
    if (sixel_screen_open(&options, &s) != SIXEL_SCREEN_OK) return 2;
    puts("OPEN"); fflush(stdout);
    while ((command = getchar()) != EOF && command != 'q') {
        sixel_screen_result result;
        size_t offset = 0;
        if (command == 's') {
            sixel_screen_event event;
            if (sixel_screen_poll_event(s, 100, &event) != SIXEL_SCREEN_OK ||
                event.type != SIXEL_SCREEN_EVENT_RESIZE || event.data.resize.canvas_changed)
                return 9;
            printf("RESIZE %zu %zu %zu %zu\n", event.data.resize.rows,
                   event.data.resize.columns, event.data.resize.pixel_width,
                   event.data.resize.pixel_height);
            fflush(stdout);
            continue;
        }
        if (command == 'i' || command == 't') offset = 21 * STRIDE + 25 * 3;
        else if (command == 'e') offset = 34 * STRIDE + 95 * 3;
        else if (command == 'b') offset = 89 * STRIDE + 37 * 3;
        else if (command == 'n') offset = 25 * STRIDE + 33 * 3;
        if (offset) memcpy(pixels + offset,
                           colors[command == 't' ? 5 : command == 'b' ? 0 : 6], 3);
        if (command == 'p') for (y = 8; y < 20; ++y) for (x = 8; x < 20; ++x) {
            unsigned char *p = pixels + y * STRIDE + x * 3;
            p[0] = 120; p[1] = 60; p[2] = 180;
        }
        if (baseline) { free(s->plain_previous); s->plain_previous = NULL; }
        if (command == 't') {
            unsigned char padding[4096] = {0};
            int64_t saturated_until = ss_now_ms() + 100;
            for (;;) {
                ssize_t n = write(s->output_fd, padding, sizeof(padding));
                if (n > 0 || (n < 0 && errno == EINTR)) continue;
                if (n >= 0 || (errno != EAGAIN && errno != EWOULDBLOCK)) return 3;
                /* The driver can move bytes into the master's queue after an
                 * initial EAGAIN. Keep filling until that movement settles. */
                result = ss_wait_fd(s->output_fd, POLLOUT, saturated_until);
                if (result == SIXEL_SCREEN_TIMEOUT) break;
                if (result != SIXEL_SCREEN_OK) return 3;
            }
        }
        memcpy(supplied, pixels, sizeof(supplied));
        result = sixel_screen_present(s, &frame);
        memset(supplied, 0x11, sizeof(supplied));
        if (command == 't') {
            if (result != SIXEL_SCREEN_TIMEOUT || s->plain_previous) {
                fprintf(stderr, "pressure result=%d reference=%d offset=%zu length=%zu\n",
                        result, s->plain_previous != NULL, s->output_offset, s->output_length);
                return 4;
            }
        } else if (command == 'X') {
            if (result != SIXEL_SCREEN_UNSUPPORTED || s->plain_previous) return 8;
        } else if (result != SIXEL_SCREEN_OK) return 5;
        printf("STEP %c %d %zu\n", command, result, s->output_offset);
        fflush(stdout);
    }
    if (sixel_screen_close(s) != SIXEL_SCREEN_OK) return 6;
    puts("CLOSE"); fflush(stdout);
    return 0;
}
