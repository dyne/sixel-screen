/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Dyne.org foundation
 * Designed, written and maintained by Denis Roio <jaromil@dyne.org>
 */
#include "session.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int queued_canvas_events(void)
{
    sixel_screen_session s = {0};
    sixel_screen_event event;
    int fds[2];
    s.input_fd = -1;
    s.caps = (sixel_screen_capabilities){SIXEL_SCREEN_LIVE_RESIZE, 8, 6, 2, 2};
    s.visible_caps = s.caps;
    s.canvas_event_pending = 1;
    if (sixel_screen_poll_event(&s, 0, &event) != SIXEL_SCREEN_OK ||
        event.type != SIXEL_SCREEN_EVENT_RESIZE || !event.data.resize.canvas_changed ||
        sixel_screen_poll_event(&s, 0, &event) != SIXEL_SCREEN_IO_ERROR) return 0;
    if (pipe(fds)) return 0;
    s.output_fd = fds[1]; s.output = malloc(1);
    if (!s.output) return 0;
    s.output[0] = 'X'; s.output_length = 1; s.output_is_frame = 1;
    s.output_caps = (sixel_screen_capabilities){SIXEL_SCREEN_LIVE_RESIZE, 16, 12, 4, 4};
    if (sixel_screen_poll_event(&s, 0, &event) != SIXEL_SCREEN_OK ||
        !event.data.resize.canvas_changed || event.data.resize.pixel_width != 16 ||
        sixel_screen_poll_event(&s, 0, &event) != SIXEL_SCREEN_IO_ERROR) return 0;
    close(fds[0]); close(fds[1]);
    return 1;
}

static void state(sixel_screen_session *s, sixel_screen_result result,
                  const sixel_screen_event *event)
{
    sixel_screen_capabilities caps;
    sixel_screen_get_capabilities(s, &caps);
    printf("{\"result\":%d,\"count\":%zu,\"inflight\":%u,\"active\":%d,"
        "\"offset\":%zu,\"packet\":%zu,\"sequence\":%llu,\"generation\":%llu,"
        "\"written\":%u,\"reference\":%u,\"pending\":%zu,\"latest\":%zu,"
        "\"caps\":[%zu,%zu,%zu,%zu],\"target\":[%zu,%zu,%zu,%zu],\"event\":",
        result, s->outstanding_count, s->output_frame_id, s->output_is_frame,
        s->output_offset, s->output_length, (unsigned long long)s->frame_sequence,
        (unsigned long long)s->stream_generation, s->written_frame_id, s->ack_reference_id,
        s->pending_frame.length, s->latest_frame.length,
        caps.canvas_width, caps.canvas_height, caps.columns, caps.rows,
        s->caps.canvas_width, s->caps.canvas_height, s->caps.columns, s->caps.rows);
    if (event && event->type == SIXEL_SCREEN_EVENT_RESIZE)
        printf("[%zu,%zu,%zu,%zu,%d]", event->data.resize.columns,
            event->data.resize.rows, event->data.resize.pixel_width,
            event->data.resize.pixel_height, event->data.resize.canvas_changed);
    else printf("null");
    printf("}\n"); fflush(stdout);
}

int main(int argc, char **argv)
{
    sixel_screen_session *s;
    sixel_screen_options options;
    char command[128];
    size_t width, height;
    int timeout;
    unsigned seed;
    if (argc != 4 || !queued_canvas_events()) return 1;
    puts("FIXTURES 2"); fflush(stdout);
    width = (size_t)atoi(argv[2]); height = (size_t)atoi(argv[3]);
    options = (sixel_screen_options){atoi(argv[1]), atoi(argv[1]), 500};
    if (sixel_screen_open(&options, &s) != SIXEL_SCREEN_OK) return 2;
    printf("OPEN %u\n", s->caps.features); fflush(stdout);
    while (fgets(command, sizeof(command), stdin)) {
        if (sscanf(command, "s %u", &seed) == 1) {
            size_t stride = width*3+7, x, y;
            unsigned char *pixels = malloc(stride*height);
            sixel_screen_frame frame;
            sixel_screen_result result;
            if (!pixels) return 3;
            memset(pixels, 0x7d, stride*height);
            for (y=0; y<height; ++y) for (x=0; x<width; ++x) {
                unsigned v = (unsigned)(y*width+x+1)+seed*7919u;
                unsigned char *p = pixels+y*stride+x*3;
                v ^= v<<13; v ^= v>>17; v ^= v<<5;
                if (s->caps.features & SIXEL_SCREEN_RGB24) {
                    p[0]=(unsigned char)v; p[1]=(unsigned char)(v>>8); p[2]=(unsigned char)(v>>16);
                } else {
                    p[0]=v&1?255:0; p[1]=v&2?255:0; p[2]=v&4?255:0;
                }
            }
            frame = (sixel_screen_frame){pixels,width,height,stride,(height-1)*stride+width*3};
            result = sixel_screen_present(s,&frame);
            memset(pixels,0x11,stride*height); free(pixels);
            state(s,result,NULL);
        } else if (sscanf(command,"p %d",&timeout)==1) {
            sixel_screen_event event;
            sixel_screen_result result=sixel_screen_poll_event(s,timeout,&event);
            state(s,result,result==SIXEL_SCREEN_OK?&event:NULL);
        } else if (command[0]=='q') break;
    }
    printf("CLOSE %d\n",sixel_screen_close(s));
    return 0;
}
