/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Dyne.org foundation
 * Designed, written and maintained by Denis Roio <jaromil@dyne.org>
 */
#define _POSIX_C_SOURCE 200809L
#include "session.h"
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static volatile sig_atomic_t interruptions;
static void interrupt_handler(int signal_number)
{
    (void)signal_number; ++interruptions;
}

static void dump_pending(const char *label, sixel_screen_session *s, int result)
{
    size_t i;
    printf("%s %d %zu ", label, result, s->pending_length);
    for (i = 0; i < s->pending_length; ++i) printf("%02x", s->pending[i]);
    printf(" %u %u %d\n", s->last_ack, s->last_nak, (int)interruptions);
    fflush(stdout);
}

int main(int argc, char **argv)
{
    sixel_screen_options options;
    sixel_screen_session *s = NULL;
    sixel_screen_result result;
    struct sigaction action = {0};
    int command, saved_flags;
    if (argc != 3) return 2;
    action.sa_handler = interrupt_handler;
    sigemptyset(&action.sa_mask);
    if (sigaction(SIGUSR1, &action, NULL)) return 3;
    if (sixel_screen_close(NULL) != SIXEL_SCREEN_OK) return 4;
    {
        /* Exercise size_t overflow directly, including on 64-bit hosts where
         * real PTY dimensions cannot reach SIZE_MAX. */
        sixel_screen_session geometry = {0};
        geometry.caps.columns = SIZE_MAX; geometry.caps.rows = 1;
        if (ss_session_resolve_geometry(&geometry) != SIXEL_SCREEN_UNSUPPORTED ||
            geometry.caps.canvas_width != 0) return 5;
        geometry.caps.columns = 1; geometry.caps.rows = SIZE_MAX;
        if (ss_session_resolve_geometry(&geometry) != SIXEL_SCREEN_UNSUPPORTED ||
            geometry.caps.canvas_height != 0) return 6;
    }
    options.input_fd = options.output_fd = atoi(argv[1]);
    options.startup_timeout_ms = atoi(argv[2]);
    saved_flags = fcntl(options.input_fd, F_GETFL);
    result = sixel_screen_open(&options, &s);
    if (result != SIXEL_SCREEN_OK) {
        printf("FAIL %d %d %d\n", result, (int)interruptions,
               fcntl(options.input_fd, F_GETFL) == saved_flags);
        return s != NULL;
    }
    dump_pending("OPEN", s, result);
    while ((command = getchar()) != EOF) {
        if (command == 'r' || command == 'h') {
            int64_t deadline = ss_now_ms() + 120;
            do { result = ss_session_read(s, deadline); } while (result == SIXEL_SCREEN_OK);
            dump_pending("READ", s, result);
        } else if (command == 'd') {
            dump_pending("DRAIN", s, SIXEL_SCREEN_OK);
            s->pending_length = 0;
        } else if (command == 'w') {
            size_t length = 262144;
            unsigned char *packet = malloc(length);
            if (!packet) return 7;
            memset(packet, 'A', length);
            memcpy(packet, "\033Pq", 3); memcpy(packet + length - 2, "\033\\", 2);
            result = ss_session_write_packet(s, packet, length, ss_now_ms() + 100);
            memset(packet, 'Z', length); free(packet);
            printf("WRITE %d %zu %zu\n", result, s->output_length, s->output_offset);
            fflush(stdout);
        } else if (command == 'f') {
            result = ss_session_flush(s, ss_now_ms() + 1500);
            if (result == SIXEL_SCREEN_OK)
                result = ss_session_write_packet(s, "\033PqBBB\033\\", 8, ss_now_ms() + 500);
            printf("FLUSH %d %d\n", result, (int)interruptions);
            fflush(stdout);
        } else if (command == 'c') break;
    }
    result = sixel_screen_close(s);
    printf("CLOSE %d %d %d\n", result,
           fcntl(options.input_fd, F_GETFL) == saved_flags,
           fcntl(options.input_fd, F_GETFD) >= 0);
    return 0;
}
