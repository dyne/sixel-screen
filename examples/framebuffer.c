/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Dyne.org foundation
 * Designed, written and maintained by Denis Roio <jaromil@dyne.org>
 */
#define _POSIX_C_SOURCE 200809L
#include <sixel-screen.h>
#include <inttypes.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

/* Run with terminal, then type q or Escape to exit. Choose checksum to avoid
 * all tty I/O; redirect stdout or use --report FILE to see its value. --report
 * also records capabilities/events separately from an active terminal canvas. */

enum { WIDTH = 32, HEIGHT = 24 };
static volatile sig_atomic_t interrupted;

static void stop(int signal_number)
{
    (void)signal_number;
    interrupted = 1;
}

/* The existing CPU renderer: neither output choice nor terminal state enters
 * this function. Both presenters below consume precisely these bytes. */
static void draw(unsigned char *pixels)
{
    size_t x, y;
    for (y = 0; y < HEIGHT; ++y)
        for (x = 0; x < WIDTH; ++x) {
            unsigned color = (unsigned)((x / 8 + y / 6) % 8);
            size_t at = (y * WIDTH + x) * 3;
            pixels[at] = (color & 1) ? 255 : 0;
            pixels[at + 1] = (color & 2) ? 255 : 0;
            pixels[at + 2] = (color & 4) ? 255 : 0;
        }
}

static int checksum(const sixel_screen_frame *frame, FILE *report)
{
    uint64_t value = UINT64_C(14695981039346656037);
    size_t x, y;
    for (y = 0; y < frame->height; ++y)
        for (x = 0; x < frame->width * 3; ++x) {
            value ^= frame->pixels[y * frame->stride + x];
            value *= UINT64_C(1099511628211);
        }
    /* A checksum presenter needs no tty. Send the result to the explicit sink
     * or redirected stdout, leaving an attached display completely untouched. */
    if (report) return fprintf(report, "checksum %016" PRIx64 "\n", value) < 0;
    if (!isatty(STDOUT_FILENO))
        return printf("checksum %016" PRIx64 "\n", value) < 0;
    return 0;
}

static void report_event(FILE *report, const sixel_screen_event *event)
{
    size_t i;
    if (!report) return;
    switch (event->type) {
    case SIXEL_SCREEN_EVENT_TEXT:
        fprintf(report, "text %u ", event->modifiers);
        for (i = 0; i < event->data.text.length; ++i)
            fprintf(report, "%02x", event->data.text.utf8[i]);
        fputc('\n', report);
        break;
    case SIXEL_SCREEN_EVENT_KEY:
        fprintf(report, "key %u %d\n", event->modifiers, (int)event->data.key.code);
        break;
    case SIXEL_SCREEN_EVENT_MOUSE:
        fprintf(report, "mouse %u %d %d %zu %zu %u %d\n", event->modifiers,
                (int)event->data.mouse.action, (int)event->data.mouse.unit,
                event->data.mouse.x, event->data.mouse.y,
                event->data.mouse.button, event->data.mouse.wheel);
        break;
    case SIXEL_SCREEN_EVENT_RESIZE:
        fprintf(report, "resize %zu %zu %zu %zu %d\n", event->data.resize.columns,
                event->data.resize.rows, event->data.resize.pixel_width,
                event->data.resize.pixel_height, event->data.resize.canvas_changed);
        break;
    }
    fflush(report);
}

int main(int argc, char **argv)
{
    unsigned char pixels[WIDTH * HEIGHT * 3];
    sixel_screen_frame frame = {pixels, WIDTH, HEIGHT, WIDTH * 3, sizeof pixels};
    sixel_screen_options options = {STDIN_FILENO, STDOUT_FILENO, 500};
    sixel_screen_session *session = NULL;
    sixel_screen_capabilities capabilities;
    sixel_screen_result result, closed;
    struct sigaction action;
    FILE *report = NULL;
    int status = 0;
    if ((argc != 2 && argc != 4) ||
        (strcmp(argv[1], "terminal") && strcmp(argv[1], "checksum")) ||
        (argc == 4 && strcmp(argv[2], "--report"))) {
        fprintf(stderr, "usage: %s terminal|checksum [--report FILE]\n", argv[0]);
        return 2;
    }
    if (argc == 4 && !(report = fopen(argv[3], "w"))) {
        perror("report");
        return 1;
    }
    draw(pixels);
    if (!strcmp(argv[1], "checksum")) {
        status = checksum(&frame, report);
        goto done;
    }
    /* App policy: a redirected stream or unsupported/silent tty uses checksum.
     * The checksum launch branch above never opens or probes the terminal. */
    if (!isatty(options.input_fd) || !isatty(options.output_fd)) {
        if (report) fprintf(report, "fallback absent-tty\n");
        status = checksum(&frame, report);
        goto done;
    }
    memset(&action, 0, sizeof action);
    action.sa_handler = stop;
    sigemptyset(&action.sa_mask);
    if (sigaction(SIGINT, &action, NULL) || sigaction(SIGTERM, &action, NULL)) {
        status = 1;
        goto done;
    }
    result = sixel_screen_open(&options, &session);
    if (result == SIXEL_SCREEN_UNSUPPORTED || result == SIXEL_SCREEN_TIMEOUT) {
        if (report) fprintf(report, "fallback %d\n", (int)result);
        status = checksum(&frame, report);
        goto done;
    }
    if (result != SIXEL_SCREEN_OK) { status = 1; goto done; }
    result = sixel_screen_get_capabilities(session, &capabilities);
    if (result == SIXEL_SCREEN_OK && report) {
        fprintf(report, "open %u %zu %zu\n", capabilities.features,
                capabilities.canvas_width, capabilities.canvas_height);
        fflush(report);
    }
    if (result == SIXEL_SCREEN_OK) result = sixel_screen_present(session, &frame);
    /* A timed-out owned packet can finish during subsequent event polls. */
    if (result == SIXEL_SCREEN_TIMEOUT) result = SIXEL_SCREEN_OK;
    while (result == SIXEL_SCREEN_OK && !interrupted) {
        sixel_screen_event event;
        result = sixel_screen_poll_event(session, 100, &event);
        if (result == SIXEL_SCREEN_TIMEOUT) { result = SIXEL_SCREEN_OK; continue; }
        if (result != SIXEL_SCREEN_OK) break;
        report_event(report, &event);
        if ((event.type == SIXEL_SCREEN_EVENT_TEXT && event.data.text.length == 1 &&
             event.data.text.utf8[0] == 'q') ||
            (event.type == SIXEL_SCREEN_EVENT_KEY && event.data.key.code == SIXEL_SCREEN_KEY_ESCAPE))
            break;
        /* The app's renderer keeps its buffer; resize uses the same scene.
         * The library clips/black-fills and advances negotiated geometry. */
        if (event.type == SIXEL_SCREEN_EVENT_RESIZE) {
            result = sixel_screen_present(session, &frame);
            if (result == SIXEL_SCREEN_TIMEOUT) result = SIXEL_SCREEN_OK;
        }
    }
    closed = sixel_screen_close(session);
    if (report) fprintf(report, "close %d\n", (int)closed);
    status = (result != SIXEL_SCREEN_OK && result != SIXEL_SCREEN_DISCONNECTED) ||
             closed != SIXEL_SCREEN_OK;
done:
    if (report && fclose(report)) status = 1;
    if (status) fprintf(stderr, "framebuffer output failed\n");
    return status;
}
