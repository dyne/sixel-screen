/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Dyne.org foundation
 * Designed, written and maintained by Denis Roio <jaromil@dyne.org>
 */
#define _POSIX_C_SOURCE 200809L
#include "session.h"
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* No extension is advertised until its production rendering/recovery gates
 * pass. The separate test executable compiles a candidate backend table. */
#ifdef SS_TEST_CAPABILITIES
#define SS_IMPLEMENTED_FEATURES 23u
#else
#define SS_IMPLEMENTED_FEATURES 23u
#endif

int64_t ss_now_ms(void)
{
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t) != 0) return -1;
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

sixel_screen_result ss_wait_fd(int fd, short events, int64_t deadline)
{
    struct pollfd p = {fd, events, 0};
    for (;;) {
        int64_t now = ss_now_ms(), remaining;
        int result;
        if (now < 0) return SIXEL_SCREEN_IO_ERROR;
        remaining = deadline - now;
        /* Zero is an explicit nonblocking probe. Positive deadlines remain
         * absolute, including across EINTR and every partial read/write. */
        if (deadline != 0 && remaining <= 0) return SIXEL_SCREEN_TIMEOUT;
        result = poll(&p, 1, deadline == 0 ? 0 :
                      remaining > INT_MAX ? INT_MAX : (int)remaining);
        if (result < 0 && errno == EINTR) {
            if (deadline == 0) return SIXEL_SCREEN_TIMEOUT;
            continue;
        }
        if (result < 0) return SIXEL_SCREEN_IO_ERROR;
        if (!result) return SIXEL_SCREEN_TIMEOUT;
        if (p.revents & POLLNVAL) return SIXEL_SCREEN_IO_ERROR;
        if ((events & POLLIN) && (p.revents & POLLIN)) return SIXEL_SCREEN_OK;
        if (p.revents & (POLLERR | POLLHUP)) return SIXEL_SCREEN_DISCONNECTED;
        if (p.revents & events) return SIXEL_SCREEN_OK;
    }
}

sixel_screen_result ss_session_flush(sixel_screen_session *s, int64_t deadline)
{
    if (s->output_error != SIXEL_SCREEN_OK) return s->output_error;
    while (s->output_offset < s->output_length) {
        sixel_screen_result result = ss_wait_fd(s->output_fd, POLLOUT, deadline);
        ssize_t n;
        if (result == SIXEL_SCREEN_TIMEOUT) return result;
        if (result != SIXEL_SCREEN_OK) return s->output_error = result;
        n = write(s->output_fd, s->output + s->output_offset,
                  s->output_length - s->output_offset);
        if (n < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)) continue;
        if (n <= 0) return s->output_error = SIXEL_SCREEN_IO_ERROR;
        if (s->output_sets_plain_mode) s->plain_mode_changed = 1;
        s->output_offset += (size_t)n;
    }
    if (s->output_is_frame) {
        sixel_screen_result result = ss_frame_written(s);
        if (result != SIXEL_SCREEN_OK) return s->output_error = result;
    }
    free(s->output); s->output = NULL;
    s->output_offset = s->output_length = 0;
    s->output_sets_plain_mode = 0;
    return SIXEL_SCREEN_OK;
}

sixel_screen_result ss_session_write_packet(sixel_screen_session *s,
    const void *bytes, size_t length, int64_t deadline)
{
    sixel_screen_result result = ss_session_flush(s, deadline);
    if (result != SIXEL_SCREEN_OK || !length) return result;
    s->output = malloc(length);
    if (!s->output) return SIXEL_SCREEN_NO_MEMORY;
    memcpy(s->output, bytes, length);
    s->output_length = length;
    return ss_session_flush(s, deadline);
}

/* Strict bounded unsigned decimal parameters, including wire digit limits. */
static int numbers(const char *p, unsigned *v, size_t *count, size_t max,
                   unsigned digits)
{
    size_t n = 0;
    while (*p) {
        unsigned value = 0, used = 0;
        if (n == max) return 0;
        do {
            if (*p < '0' || *p > '9' || ++used > digits) return 0;
            value = value * 10 + (unsigned)(*p++ - '0');
        } while (*p && *p != ';');
        v[n++] = value;
        if (*p && !*++p) return 0;
    }
    *count = n;
    return n != 0;
}

static int retain(sixel_screen_session *s, const unsigned char *p, size_t n)
{
    if (n > sizeof(s->pending) - s->pending_length) return 0;
    memcpy(s->pending + s->pending_length, p, n);
    memset(s->standalone_escape + s->pending_length, 0, n);
    s->pending_length += n;
    return 1;
}

static int route_csi(sixel_screen_session *s, unsigned char final)
{
    char *parameters = (char *)s->sequence + 2;
    unsigned values[32];
    size_t count = 0, i;
    if (*parameters == '=') {
        /* Reserve private replies even when unsolicited, malformed or late. */
        if (final == 's' || final == 'n' || final == 'x' || final == 'u' || final == 'w') {
            if (final == 's' && s->opening && !s->offered &&
                numbers(parameters + 1, values, &count, 3, 5) && count == 3 &&
                values[0] == 1 && values[2] >= 48 && values[2] <= 768) {
                s->offer = values[1]; s->offered = 1;
            } else if ((final == 'n' || final == 'x') &&
                       numbers(parameters + 1, values, &count, 1, 6) &&
                       count == 1 && values[0] != 0) {
                if (final == 'n') s->last_ack = values[0];
                else s->last_nak = values[0];
                ss_ack_feedback(s, values[0], final == 'x');
            }
            return 1;
        }
    } else if (*parameters == '?' && final == 'c') {
        if (s->opening && numbers(parameters + 1, values, &count, 32, 5)) {
            s->da = 1;
            for (i = 1; i < count; ++i) if (values[i] == 4) s->da = 2;
        }
        return 1;
    } else if (*parameters == '?' && final == 'y') {
        /* DECRPM responses are controls, never application keystrokes. */
        size_t length = strlen(parameters);
        if (length && parameters[length - 1] == '$') {
            parameters[length - 1] = 0;
            if (numbers(parameters + 1, values, &count, 2, 5) && count == 2) {
                if (values[0] == 80 && s->plain_started && !s->plain_mode_seen && values[1] <= 4) {
                    s->plain_mode_seen = 1;
                    s->plain_mode_initial = values[1];
                } else if (values[0] == 6 && s->plain_started) {
                    /* DECRPM reports reset (2) or permanently reset (4). */
                    s->plain_origin_reset = values[1] == 2 || values[1] == 4;
                } else ss_input_mode_reply(s, values[0], values[1]);
            }
            parameters[length - 1] = '$';
        }
        return 1;
    } else if (final == 't' && numbers(parameters, values, &count, 3, 5) && count == 3) {
        if (values[0] == 4) {
            if (s->opening) {
                s->caps.canvas_width = values[2]; s->caps.canvas_height = values[1];
            }
            return 1;
        }
        if (values[0] == 6) {
            if (s->opening) { s->cell_width = values[2]; s->cell_height = values[1]; }
            return 1;
        }
    }
    return 0;
}

static int consume_byte(sixel_screen_session *s, unsigned char byte)
{
    if (s->reader_state == SS_STRING || s->reader_state == SS_STRING_ESCAPE) {
        if (byte == 0x18 || byte == 0x1a ||
            (s->reader_state == SS_STRING_ESCAPE && byte == '\\') ||
            (s->string_is_osc && byte == 7)) {
            s->reader_state = SS_TEXT;
        } else s->reader_state = byte == 27 ? SS_STRING_ESCAPE : SS_STRING;
        return 1;
    }
    if (s->reader_state != SS_TEXT && (byte == 0x18 || byte == 0x1a)) {
        s->reader_state = SS_TEXT; s->sequence_length = 0;
        return 1;
    }
    if (byte == 27) {
        /* ESC cancels a partial control sequence. A preceding standalone ESC
         * remains input when a new ESC starts a reply (Escape then DA1). */
        if (s->reader_state == SS_ESCAPE) {
            if (!retain(s, s->sequence, 1)) return 0;
            s->standalone_escape[s->pending_length - 1] = 1;
        }
        s->sequence[0] = byte; s->sequence_length = 1; s->reader_state = SS_ESCAPE;
        s->escape_started = ss_now_ms();
        return 1;
    }
    if (s->reader_state == SS_TEXT) return retain(s, &byte, 1);
    if (s->reader_state == SS_ESCAPE) {
        if (byte == '[') {
            s->sequence[s->sequence_length++] = byte; s->reader_state = SS_CSI;
        } else if (byte == 'P' || byte == ']' || byte == '_' || byte == '^' || byte == 'X') {
            s->string_is_osc = byte == ']'; s->reader_state = SS_STRING;
            s->sequence_length = 0;
        } else {
            if (!retain(s, s->sequence, 1) || !retain(s, &byte, 1)) return 0;
            s->reader_state = SS_TEXT; s->sequence_length = 0;
        }
        return 1;
    }
    if (s->reader_state == SS_CSI && s->sequence_length == sizeof(s->sequence) - 1) {
        s->sequence_length = 0; s->reader_state = SS_CSI_DISCARD;
    }
    if (s->reader_state == SS_CSI_DISCARD) {
        if (byte >= 0x40 && byte <= 0x7e) s->reader_state = SS_TEXT;
        return 1;
    }
    if (byte >= 0x40 && byte <= 0x7e) {
        s->sequence[s->sequence_length] = 0;
        if (!route_csi(s, byte)) {
            s->sequence[s->sequence_length++] = byte;
            if (!retain(s, s->sequence, s->sequence_length)) return 0;
        }
        s->sequence_length = 0; s->reader_state = SS_TEXT;
    } else s->sequence[s->sequence_length++] = byte;
    return 1;
}

sixel_screen_result ss_session_read(sixel_screen_session *s, int64_t deadline)
{
    /* Reserve space for any complete buffered input sequence before reading;
     * queue pressure must leave subsequent terminal bytes unread. */
    if (sizeof(s->pending) - s->pending_length < sizeof(s->sequence))
        return SIXEL_SCREEN_NO_MEMORY;
    for (;;) {
        unsigned char byte;
        ssize_t n;
        sixel_screen_result result = ss_wait_fd(s->input_fd, POLLIN, deadline);
        if (result != SIXEL_SCREEN_OK) return result;
        n = read(s->input_fd, &byte, 1);
        if (n < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)) continue;
        if (n < 0) return SIXEL_SCREEN_IO_ERROR;
        if (n == 0) return SIXEL_SCREEN_DISCONNECTED;
        return consume_byte(s, byte) ? SIXEL_SCREEN_OK : SIXEL_SCREEN_NO_MEMORY;
    }
}

static int same_terminal(int input_fd, int output_fd,
                         const struct stat *input, const struct stat *output)
{
#ifdef TIOCGDEV
    unsigned int input_device, output_device;
    /* /dev/tty names the controlling tty through a different inode. Linux
     * exposes the actual terminal device, including through that alias. */
    if (ioctl(input_fd, TIOCGDEV, &input_device) == 0 &&
        ioctl(output_fd, TIOCGDEV, &output_device) == 0)
        return input_device == output_device;
#else
    (void)input_fd; (void)output_fd;
#endif
    return input->st_dev == output->st_dev && input->st_ino == output->st_ino;
}

sixel_screen_result ss_session_resolve_geometry(sixel_screen_session *s)
{
    size_t cell_width = s->cell_width ? s->cell_width : 8;
    size_t cell_height = s->cell_height ? s->cell_height : 16;
    if (!s->caps.columns || !s->caps.rows) return SIXEL_SCREEN_UNSUPPORTED;
    if (!s->caps.canvas_width || !s->caps.canvas_height) {
        if (s->caps.columns > SIZE_MAX / cell_width ||
            s->caps.rows > SIZE_MAX / cell_height) return SIXEL_SCREEN_UNSUPPORTED;
        s->caps.canvas_width = s->caps.columns * cell_width;
        s->caps.canvas_height = s->caps.rows * cell_height;
    }
    return SIXEL_SCREEN_OK;
}

static int set_flags(int fd, int flags)
{
    int result;
    do { result = fcntl(fd, F_SETFL, flags); } while (result < 0 && errno == EINTR);
    return result;
}

static int set_termios(int fd, const struct termios *attributes)
{
    int result;
    do { result = tcsetattr(fd, TCSANOW, attributes); } while (result < 0 && errno == EINTR);
    return result;
}

static int cancel_packet(sixel_screen_session *s, int64_t deadline)
{
    for (;;) {
        ssize_t n;
        if (ss_wait_fd(s->output_fd, POLLOUT, deadline) != SIXEL_SCREEN_OK) return -1;
        n = write(s->output_fd, "\030", 1);
        if (n < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)) continue;
        return n == 1 ? 0 : -1;
    }
}

sixel_screen_result sixel_screen_close(sixel_screen_session *s)
{
    sixel_screen_result result = SIXEL_SCREEN_OK;
    int64_t now, deadline;
    if (!s) return result;
    now = ss_now_ms(); deadline = now + 100;
    if (s->output_offset && s->output_offset < s->output_length &&
        s->output_error == SIXEL_SCREEN_OK) {
        /* Cancel a partially sent control string before relinquishing the tty.
         * Cleanup stays bounded even if the peer refuses to read. */
        if (now < 0 || cancel_packet(s, deadline)) result = SIXEL_SCREEN_IO_ERROR;
    }
    free(s->output); s->output = NULL;
    s->output_offset = s->output_length = 0;
    s->output_frame_id = 0;
    s->output_is_frame = 0;
    if (s->mouse_started && (now < 0 ||
        ss_input_restore_modes(s, deadline) != SIXEL_SCREEN_OK)) result = SIXEL_SCREEN_IO_ERROR;
    if (s->plain_mode_changed && (now < 0 || ss_session_write_packet(s,
        s->plain_mode_initial == 1 || s->plain_mode_initial == 3
            ? "\033[?80h" : "\033[?80l", 6, deadline) != SIXEL_SCREEN_OK))
        result = SIXEL_SCREEN_IO_ERROR;
    if (s->termios_saved && set_termios(s->input_fd, &s->saved_termios))
        result = SIXEL_SCREEN_IO_ERROR;
    if (s->flags_saved) {
        if (set_flags(s->input_fd, s->input_flags) < 0)
            result = SIXEL_SCREEN_IO_ERROR;
        if (set_flags(s->output_fd, s->output_flags) < 0)
            result = SIXEL_SCREEN_IO_ERROR;
    }
    free(s->output);
    free(s->plain_previous);
    free(s->rgb_previous);
    if (s->pending_pixels != s->latest_pixels) free(s->pending_pixels);
    free(s->latest_pixels);
    free(s);
    return result;
}

sixel_screen_result sixel_screen_get_capabilities(sixel_screen_session *s,
                                                sixel_screen_capabilities *out)
{
    if (!s || !out) return SIXEL_SCREEN_INVALID_ARGUMENT;
    *out = s->caps.features & SIXEL_SCREEN_LIVE_RESIZE ? s->visible_caps : s->caps;
    return SIXEL_SCREEN_OK;
}

sixel_screen_result sixel_screen_open(const sixel_screen_options *options,
                                    sixel_screen_session **out)
{
    sixel_screen_session *s;
    struct termios raw;
    struct stat input_stat, output_stat;
    struct winsize size = {0};
    int64_t started, deadline;
    sixel_screen_result result = SIXEL_SCREEN_IO_ERROR;
    if (!out) return SIXEL_SCREEN_INVALID_ARGUMENT;
    *out = NULL;
    if (!options || options->input_fd < 0 || options->output_fd < 0 ||
        options->startup_timeout_ms <= 0) return SIXEL_SCREEN_INVALID_ARGUMENT;
    if (!isatty(options->input_fd) || !isatty(options->output_fd))
        return SIXEL_SCREEN_UNSUPPORTED;
    if (fstat(options->input_fd, &input_stat) ||
        fstat(options->output_fd, &output_stat)) return SIXEL_SCREEN_IO_ERROR;
    if (!same_terminal(options->input_fd, options->output_fd,
                       &input_stat, &output_stat)) return SIXEL_SCREEN_INVALID_ARGUMENT;
    s = calloc(1, sizeof(*s));
    if (!s) return SIXEL_SCREEN_NO_MEMORY;
    s->input_fd = options->input_fd; s->output_fd = options->output_fd;
    s->input_flags = fcntl(s->input_fd, F_GETFL);
    s->output_flags = fcntl(s->output_fd, F_GETFL);
    if (s->input_flags < 0 || s->output_flags < 0) goto fail;
    if ((s->input_flags & O_ACCMODE) == O_WRONLY ||
        (s->output_flags & O_ACCMODE) == O_RDONLY) {
        result = SIXEL_SCREEN_INVALID_ARGUMENT; goto fail;
    }
    if (tcgetattr(s->input_fd, &s->saved_termios)) goto fail;
    s->termios_saved = 1;
    raw = s->saved_termios;
    raw.c_iflag &= ~(IGNBRK | BRKINT | PARMRK | ISTRIP | INLCR | IGNCR | ICRNL | IXON);
    raw.c_oflag &= ~OPOST;
    raw.c_lflag &= ~(ECHO | ECHONL | ICANON | ISIG | IEXTEN);
    raw.c_cflag &= ~(CSIZE | PARENB); raw.c_cflag |= CS8;
    raw.c_cc[VMIN] = 1; raw.c_cc[VTIME] = 0;
    if (set_termios(s->input_fd, &raw)) goto fail;
    s->flags_saved = 1;
    if (set_flags(s->input_fd, s->input_flags | O_NONBLOCK) < 0 ||
        set_flags(s->output_fd, s->output_flags | O_NONBLOCK) < 0) goto fail;
    if (!ioctl(s->input_fd, TIOCGWINSZ, &size)) {
        s->caps.columns = size.ws_col; s->caps.rows = size.ws_row;
        s->caps.canvas_width = size.ws_xpixel; s->caps.canvas_height = size.ws_ypixel;
        s->local_columns = size.ws_col; s->local_rows = size.ws_row;
        s->local_width = size.ws_xpixel; s->local_height = size.ws_ypixel;
    }
    started = ss_now_ms();
    if (started < 0) goto fail;
    deadline = started + options->startup_timeout_ms;
    {
        const char *query = s->caps.canvas_width && s->caps.canvas_height
            ? "\033[=1s\033[c" : "\033[=1s\033[14t\033[16t\033[c";
        result = ss_session_write_packet(s, query, strlen(query), deadline);
        if (result != SIXEL_SCREEN_OK) goto fail;
    }
    s->opening = 1;
    while (!s->da) {
        result = ss_session_read(s, deadline);
        if (result != SIXEL_SCREEN_OK) goto fail;
    }
    s->opening = 0;
    if (s->da != 2) { result = SIXEL_SCREEN_UNSUPPORTED; goto fail; }
    result = ss_session_resolve_geometry(s);
    if (result != SIXEL_SCREEN_OK) goto fail;
    s->caps.features = s->offer & SS_IMPLEMENTED_FEATURES;
    if (s->caps.canvas_width > 4096 || s->caps.canvas_height > 4096)
        s->caps.features &= ~(SIXEL_SCREEN_RGB24 | SIXEL_SCREEN_SCROLL_COPY);
    if ((s->caps.features & (SIXEL_SCREEN_RGB24 | SIXEL_SCREEN_ACK)) !=
        (SIXEL_SCREEN_RGB24 | SIXEL_SCREEN_ACK)) s->caps.features &= ~SIXEL_SCREEN_SCROLL_COPY;
    if (s->offered) {
        char selection[32];
        int length = snprintf(selection, sizeof(selection), "\033[=1;%us", s->caps.features);
        result = ss_session_write_packet(s, selection, (size_t)length, deadline);
        if (result != SIXEL_SCREEN_OK) goto fail;
    }
    s->visible_caps = s->caps;
    *out = s;
    return SIXEL_SCREEN_OK;
fail:
    sixel_screen_close(s);
    return result;
}
