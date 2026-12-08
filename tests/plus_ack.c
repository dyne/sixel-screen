/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Dyne.org foundation
 * Designed, written and maintained by Denis Roio <jaromil@dyne.org>
 */
#include "session.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void state(sixel_screen_session *s, sixel_screen_result result,
                  const sixel_screen_event *event)
{
    printf("{\"result\":%d,\"count\":%zu,\"inflight\":%u,\"offset\":%zu,"
           "\"packet\":%zu,\"pending\":%zu,\"pw\":%zu,\"ph\":%zu,"
           "\"next\":%u,\"written\":%u,\"history\":%d,\"type\":%d,\"text\":%d}\n",
           result, s->outstanding_count, s->output_frame_id, s->output_offset,
           s->output_length, s->pending_frame.length, s->pending_frame.width,
           s->pending_frame.height, s->next_frame_id, s->written_frame_id,
           s->ack_history_valid, event ? (int)event->type : -1,
           event && event->type == SIXEL_SCREEN_EVENT_TEXT ? event->data.text.utf8[0] : -1);
    fflush(stdout);
}

int main(int argc, char **argv)
{
    sixel_screen_options options;
    sixel_screen_session *s;
    sixel_screen_event event;
    char command[128];
    unsigned seed;
    int timeout;
    size_t width, height;
    if (argc != 2) return 1;
    options = (sixel_screen_options){atoi(argv[1]), atoi(argv[1]), 500};
    if (sixel_screen_open(&options, &s) != SIXEL_SCREEN_OK) return 2;
    printf("OPEN %u\n", s->caps.features); fflush(stdout);
    while (fgets(command, sizeof(command), stdin)) {
        if (sscanf(command, "s %u %zu %zu", &seed, &width, &height) == 3) {
            size_t stride = width * 3 + 7, x, y;
            unsigned char *pixels = malloc(stride * height);
            sixel_screen_frame frame;
            sixel_screen_result result;
            if (!pixels) return 3;
            memset(pixels, 0x7d, stride * height);
            for (y = 0; y < height; ++y) for (x = 0; x < width; ++x) {
                unsigned char *p = pixels + y * stride + x * 3;
                unsigned v = (unsigned)(y * width + x + 1) + seed * 7919u;
                v ^= v << 13; v ^= v >> 17; v ^= v << 5;
                if (s->caps.features & SIXEL_SCREEN_RGB24) {
                    p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8);
                    p[2] = (unsigned char)(v >> 16);
                } else {
                    p[0] = v & 1 ? 255 : 0;
                    p[1] = v & 2 ? 255 : 0;
                    p[2] = v & 4 ? 255 : 0;
                }
            }
            frame = (sixel_screen_frame){pixels, width, height, stride,
                                        (height - 1) * stride + width * 3};
            result = sixel_screen_present(s, &frame);
            memset(pixels, 0x11, stride * height); free(pixels);
            state(s, result, NULL);
        } else if (sscanf(command, "p %d", &timeout) == 1) {
            sixel_screen_result result = sixel_screen_poll_event(s, timeout, &event);
            state(s, result, result == SIXEL_SCREEN_OK ? &event : NULL);
        } else if (sscanf(command, "n %u", &seed) == 1) {
            if (s->outstanding_count || s->output_length || s->pending_pixels) return 4;
            s->next_frame_id = seed;
            state(s, SIXEL_SCREEN_OK, NULL);
        } else if (command[0] == 'q') break;
    }
    printf("CLOSE %d\n", sixel_screen_close(s));
    return 0;
}
