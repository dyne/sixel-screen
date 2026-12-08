/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Dyne.org foundation
 * Designed, written and maintained by Denis Roio <jaromil@dyne.org>
 */
#include "sixel-screen.h"
#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
#include <unistd.h>
int main(int argc, char **argv)
{
    sixel_screen_session *session = NULL;
    sixel_screen_capabilities caps = {0};
    sixel_screen_options options;
    sixel_screen_result result, closed = SIXEL_SCREEN_OK;
    if (argc != 4) return 2;
    options.input_fd = atoi(argv[1]); options.output_fd = atoi(argv[2]);
    if (options.output_fd == -2) {
        options.output_fd = open("/dev/tty", O_WRONLY);
        if (options.output_fd < 0) return 5;
    }
    options.startup_timeout_ms = atoi(argv[3]);
    result = sixel_screen_open(&options, &session);
    if (result == SIXEL_SCREEN_OK) {
        if (sixel_screen_get_capabilities(session, &caps) != SIXEL_SCREEN_OK) return 3;
        closed = sixel_screen_close(session);
    } else if (session != NULL) return 4;
    printf("%d %u %zu %zu %zu %zu %d\n", result, caps.features,
           caps.canvas_width, caps.canvas_height, caps.columns, caps.rows, closed);
    if (atoi(argv[2]) == -2) close(options.output_fd);
    return 0;
}
