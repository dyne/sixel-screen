/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Dyne.org foundation
 * Designed, written and maintained by Denis Roio <jaromil@dyne.org>
 */
#include "session.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void state(sixel_screen_session *s, sixel_screen_result result)
{
    printf("{\"result\":%d,\"count\":%zu,\"inflight\":%u,\"written\":%u,"
        "\"reference\":%u,\"history\":%d,\"generation\":%llu,\"repair\":%d,"
        "\"pending\":%zu,\"latest\":%zu,\"offset\":%zu,\"packet\":%zu}\n",
        result, s->outstanding_count, s->output_frame_id, s->written_frame_id,
        s->ack_reference_id, s->ack_history_valid, (unsigned long long)s->stream_generation,
        s->repair_required, s->pending_frame.length, s->latest_frame.length,
        s->output_offset, s->output_length);
    fflush(stdout);
}

int main(int argc, char **argv)
{
    sixel_screen_session *s;
    sixel_screen_options options;
    char command[2048], path[1024];
    size_t width, height;
    int timeout;
    if (argc != 4) return 1;
    options = (sixel_screen_options){atoi(argv[1]), atoi(argv[1]), 500};
    width = (size_t)atoi(argv[2]); height = (size_t)atoi(argv[3]);
    if (sixel_screen_open(&options, &s) != SIXEL_SCREEN_OK) return 2;
    printf("OPEN %u\n", s->caps.features); fflush(stdout);
    while (fgets(command, sizeof(command), stdin)) {
        if (sscanf(command, "s %1023s", path) == 1) {
            FILE *file = fopen(path, "rb");
            size_t stride = width * 3 + 7, y;
            unsigned char *pixels = malloc(stride * height);
            sixel_screen_frame frame;
            sixel_screen_result result;
            if (!file || !pixels) return 3;
            for (y = 0; y < height; ++y)
                if (fread(pixels + y * stride, 1, width * 3, file) != width * 3) return 4;
            if (fgetc(file) != EOF) return 5;
            fclose(file);
            frame = (sixel_screen_frame){pixels, width, height, stride,
                                         (height - 1) * stride + width * 3};
            result = sixel_screen_present(s, &frame);
            memset(pixels, 0x11, stride * height); free(pixels);
            state(s, result);
        } else if (sscanf(command, "p %d", &timeout) == 1) {
            sixel_screen_event event;
            state(s, sixel_screen_poll_event(s, timeout, &event));
        } else if (command[0] == 'q') break;
    }
    printf("CLOSE %d\n", sixel_screen_close(s));
    return 0;
}
