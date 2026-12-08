/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Dyne.org foundation
 * Designed, written and maintained by Denis Roio <jaromil@dyne.org>
 */
#define _POSIX_C_SOURCE 200809L
#include "session.h"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv)
{
    sixel_screen_session *session;
    sixel_screen_options options;
    sixel_screen_capabilities caps;
    sixel_screen_event event, original;
    sixel_screen_result result;
    char command[128];
    int timeout, count, fd;
    if (argc != 2) return 2;
    if (sixel_screen_poll_event(NULL, 0, &event) != SIXEL_SCREEN_INVALID_ARGUMENT) return 3;
    fd = atoi(argv[1]);
    options = (sixel_screen_options){fd, fd, 1000};
    result = sixel_screen_open(&options, &session);
    if (result != SIXEL_SCREEN_OK) return 4;
    if (sixel_screen_get_capabilities(session, &caps) != SIXEL_SCREEN_OK) return 5;
    if (sixel_screen_poll_event(session, -1, &event) != SIXEL_SCREEN_INVALID_ARGUMENT ||
        sixel_screen_poll_event(session, 0, NULL) != SIXEL_SCREEN_INVALID_ARGUMENT) return 6;
    printf("OPEN %u\n", caps.features); fflush(stdout);
    while (fgets(command, sizeof(command), stdin)) {
        if (sscanf(command, "p %d", &timeout) == 1) {
            int64_t started = ss_now_ms();
            size_t i;
            memset(&event, 0xa5, sizeof(event)); original = event;
            result = sixel_screen_poll_event(session, timeout, &event);
            printf("{\"result\":%d,\"elapsed\":%lld", result, (long long)(ss_now_ms() - started));
            if (result != SIXEL_SCREEN_OK) printf(",\"unchanged\":%d", memcmp(&event, &original, sizeof(event)) == 0);
            else {
                printf(",\"type\":%d,\"modifiers\":%u", event.type, event.modifiers);
                switch (event.type) {
                case SIXEL_SCREEN_EVENT_TEXT:
                    printf(",\"text\":\"");
                    for (i = 0; i < event.data.text.length; ++i) printf("%02x", event.data.text.utf8[i]);
                    printf("\""); break;
                case SIXEL_SCREEN_EVENT_KEY: printf(",\"key\":%d", event.data.key.code); break;
                case SIXEL_SCREEN_EVENT_MOUSE:
                    printf(",\"mouse\":[%d,%d,%zu,%zu,%u,%d]", event.data.mouse.action,
                           event.data.mouse.unit, event.data.mouse.x, event.data.mouse.y,
                           event.data.mouse.button, event.data.mouse.wheel); break;
                case SIXEL_SCREEN_EVENT_RESIZE:
                    printf(",\"resize\":[%zu,%zu,%zu,%zu,%d]", event.data.resize.columns,
                           event.data.resize.rows, event.data.resize.pixel_width,
                           event.data.resize.pixel_height, event.data.resize.canvas_changed); break;
                }
            }
            printf("}\n"); fflush(stdout);
        } else if (sscanf(command, "b %d", &count) == 1) {
            int i;
            for (i = 0; i < count; ++i) {
                result = sixel_screen_poll_event(session, 500, &event);
                if (result != SIXEL_SCREEN_OK || event.type != SIXEL_SCREEN_EVENT_TEXT ||
                    event.modifiers || event.data.text.length != 1 || event.data.text.utf8[0] != 'Q') return 7;
            }
            printf("BULK %d\n", count); fflush(stdout);
        } else if (command[0] == 'w') {
            unsigned char *packet = malloc(262144);
            if (!packet) return 8;
            memset(packet, 'A', 262144); memcpy(packet, "\033Pq", 3);
            memcpy(packet + 262142, "\033\\", 2);
            result = ss_session_write_packet(session, packet, 262144, ss_now_ms() + 80);
            free(packet);
            printf("WRITE %d %zu\n", result, session->output_offset); fflush(stdout);
        } else if (command[0] == 'g') {
            sixel_screen_get_capabilities(session, &caps);
            printf("CAPS %u %zu %zu %zu %zu\n", caps.features, caps.canvas_width,
                   caps.canvas_height, caps.columns, caps.rows); fflush(stdout);
        } else if (command[0] == 'q') break;
    }
    result = sixel_screen_close(session);
    printf("CLOSE %d %d\n", result, fcntl(fd, F_GETFD) >= 0);
    return 0;
}
