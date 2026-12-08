/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Dyne.org foundation
 * Designed, written and maintained by Denis Roio <jaromil@dyne.org>
 */
#define _POSIX_C_SOURCE 200809L
#include "session.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>

static const unsigned mouse_modes[] = {1000, 1002, 1003, 1006, 1016};

void ss_input_mode_reply(sixel_screen_session *s, unsigned mode, unsigned status)
{
    size_t i;
    if (!s->mouse_started || status > 4) return;
    for (i = 0; i < sizeof(mouse_modes) / sizeof(mouse_modes[0]); ++i) {
        int first;
        if (mouse_modes[i] != mode) continue;
        first = !s->mouse_initial_seen[i];
        if (first) {
            s->mouse_initial_seen[i] = 1;
            s->mouse_initial[i] = (unsigned char)status;
        }
        if (mode == 1016) {
            if (first) {
                /* The first query precedes our enable: reset-but-supported
                 * mode 2 becomes enabled. A final query confirms the result. */
                s->mouse_pixels = status >= 1 && status <= 3;
            } else s->mouse_pixels = status == 1 || status == 3;
        }
        return;
    }
}

static sixel_screen_result prepare_input(sixel_screen_session *s, int64_t deadline)
{
    static const char modes[] =
        "\033[?1000$p\033[?1002$p\033[?1003$p\033[?1006$p\033[?1016$p"
        "\033[?1003h\033[?1006h\033[?1016h\033[?1016$p";
    sixel_screen_result result;
    if (s->mouse_started) return ss_session_flush(s, deadline);
    result = ss_session_flush(s, deadline);
    if (result != SIXEL_SCREEN_OK) return result;
    s->mouse_started = 1;
    result = ss_session_write_packet(s, modes, sizeof(modes) - 1, deadline);
    if (result == SIXEL_SCREEN_NO_MEMORY) s->mouse_started = 0;
    return result;
}

sixel_screen_result ss_input_restore_modes(sixel_screen_session *s, int64_t deadline)
{
    char modes[128] = "\033[?1003l\033[?1002l\033[?1000l";
    size_t used = strlen(modes), i;
    for (i = 0; i < 3; ++i) {
        if (s->mouse_initial[i] == 1 || s->mouse_initial[i] == 3)
            used += (size_t)snprintf(modes + used, sizeof(modes) - used,
                                    "\033[?%uh", mouse_modes[i]);
    }
    for (i = 3; i < 5; ++i)
        used += (size_t)snprintf(modes + used, sizeof(modes) - used,
                                "\033[?%u%c", mouse_modes[i],
                                s->mouse_initial[i] == 1 || s->mouse_initial[i] == 3 ? 'h' : 'l');
    return ss_session_write_packet(s, modes, used, deadline);
}

static void consume(sixel_screen_session *s, size_t count)
{
    s->pending_length -= count;
    memmove(s->pending, s->pending + count, s->pending_length);
    memmove(s->standalone_escape, s->standalone_escape + count, s->pending_length);
}

static uint32_t modifiers(size_t parameter)
{
    return parameter >= 1 && parameter <= 8 ? (uint32_t)(parameter - 1) : 0;
}

/* A complete terminal sequence, with checked size_t decimal arithmetic. */
static int parameters(const unsigned char *p, size_t length, size_t *v,
                      size_t *count, size_t capacity)
{
    size_t n = 0, i = 0;
    if (!length) { *count = 0; return 1; }
    while (i < length) {
        size_t value = 0;
        if (n == capacity || p[i] < '0' || p[i] > '9') return 0;
        do {
            unsigned digit = (unsigned)(p[i++] - '0');
            if (value > (SIZE_MAX - digit) / 10) return 0;
            value = value * 10 + digit;
        } while (i < length && p[i] >= '0' && p[i] <= '9');
        v[n++] = value;
        if (i < length && (p[i++] != ';' || i == length)) return 0;
    }
    *count = n;
    return 1;
}

static int named_key(unsigned char final, size_t number, sixel_screen_key *key)
{
    switch (final) {
    case 'A': *key = SIXEL_SCREEN_KEY_UP; return 1;
    case 'B': *key = SIXEL_SCREEN_KEY_DOWN; return 1;
    case 'C': *key = SIXEL_SCREEN_KEY_RIGHT; return 1;
    case 'D': *key = SIXEL_SCREEN_KEY_LEFT; return 1;
    case 'H': *key = SIXEL_SCREEN_KEY_HOME; return 1;
    case 'F': *key = SIXEL_SCREEN_KEY_END; return 1;
    case 'P': case 'Q': case 'R': case 'S':
        *key = (sixel_screen_key)(SIXEL_SCREEN_KEY_F1 + final - 'P'); return 1;
    case 'Z': *key = SIXEL_SCREEN_KEY_TAB; return 1;
    case '~':
        switch (number) {
        case 1: case 7: *key = SIXEL_SCREEN_KEY_HOME; return 1;
        case 4: case 8: *key = SIXEL_SCREEN_KEY_END; return 1;
        case 2: *key = SIXEL_SCREEN_KEY_INSERT; return 1;
        case 3: *key = SIXEL_SCREEN_KEY_DELETE; return 1;
        case 5: *key = SIXEL_SCREEN_KEY_PAGE_UP; return 1;
        case 6: *key = SIXEL_SCREEN_KEY_PAGE_DOWN; return 1;
        default:
            if (number >= 11 && number <= 15) {
                *key = (sixel_screen_key)(SIXEL_SCREEN_KEY_F1 + number - 11); return 1;
            }
            if (number >= 17 && number <= 21) {
                *key = (sixel_screen_key)(SIXEL_SCREEN_KEY_F6 + number - 17); return 1;
            }
            if (number == 23 || number == 24) {
                *key = number == 23 ? SIXEL_SCREEN_KEY_F11 : SIXEL_SCREEN_KEY_F12; return 1;
            }
            return 0;
        }
    default: return 0;
    }
}

static int mouse_event(sixel_screen_session *s, const size_t *v,
                       unsigned char final, sixel_screen_event *event)
{
    size_t button = v[0], low = button & 3;
    if (button > 127 || !v[1] || !v[2]) return 0;
    event->type = SIXEL_SCREEN_EVENT_MOUSE;
    event->modifiers = (uint32_t)((button >> 2) & 7);
    event->data.mouse.unit = s->mouse_pixels ? SIXEL_SCREEN_PIXELS : SIXEL_SCREEN_CELLS;
    event->data.mouse.x = v[1] - 1; event->data.mouse.y = v[2] - 1;
    event->data.mouse.button = low == 3 ? 0 : (unsigned int)low + 1;
    if (button & 64) {
        if (low > 1 || final != 'M') return 0;
        event->data.mouse.action = SIXEL_SCREEN_MOUSE_WHEEL;
        event->data.mouse.wheel = low == 0 ? 1 : -1;
        event->data.mouse.button = 0;
    } else if (button & 32) event->data.mouse.action = SIXEL_SCREEN_MOUSE_MOVE;
    else if (final == 'm' || low == 3) event->data.mouse.action = SIXEL_SCREEN_MOUSE_RELEASE;
    else event->data.mouse.action = SIXEL_SCREEN_MOUSE_PRESS;
    return 1;
}

/* Returns 1 for an event, 0 when more bytes are needed, -1 after discarding an
 * unsupported/malformed sequence. No pointers escape the bounded input queue. */
static int next_event(sixel_screen_session *s, sixel_screen_event *event)
{
    unsigned char *p = s->pending;
    size_t length = s->pending_length, offset = 0, needed = 1, i;
    uint32_t scalar;
    if (!length) return 0;
    memset(event, 0, sizeof(*event));
    if (p[0] == 27) {
        if (s->standalone_escape[0] || length == 1 || p[1] == 27) {
            event->type = SIXEL_SCREEN_EVENT_KEY; event->data.key.code = SIXEL_SCREEN_KEY_ESCAPE;
            consume(s, 1); return 1;
        }
        if (p[1] == '[' || p[1] == 'O') {
            size_t end = 2, values[3], count = 0, start = 2;
            unsigned char final;
            int valid = 0, is_mouse;
            while (end < length && (p[end] < 0x40 || p[end] > 0x7e)) ++end;
            if (end == length) return 0;
            final = p[end];
            is_mouse = p[1] == '[' && p[2] == '<' && (final == 'M' || final == 'm');
            if (is_mouse) start = 3;
            if (parameters(p + start, end - start, values, &count, 3)) {
                if (is_mouse && count == 3) valid = mouse_event(s, values, final, event);
                else if (!is_mouse && count <= 2 &&
                         named_key(final, count ? values[0] : 0, &event->data.key.code)) {
                    event->type = SIXEL_SCREEN_EVENT_KEY;
                    event->modifiers = count == 2 ? modifiers(values[1]) : 0;
                    if (final == 'Z') event->modifiers |= SIXEL_SCREEN_SHIFT;
                    valid = 1;
                }
            }
            consume(s, end + 1); return valid ? 1 : -1;
        }
        offset = 1;
        event->modifiers = SIXEL_SCREEN_ALT;
    }
    if (p[offset] < 0x80) {
        unsigned char byte = p[offset];
        event->type = SIXEL_SCREEN_EVENT_KEY;
        if (byte == '\r' || byte == '\n') event->data.key.code = SIXEL_SCREEN_KEY_ENTER;
        else if (byte == '\t') event->data.key.code = SIXEL_SCREEN_KEY_TAB;
        else if (byte == 8 || byte == 127) event->data.key.code = SIXEL_SCREEN_KEY_BACKSPACE;
        else {
            event->type = SIXEL_SCREEN_EVENT_TEXT;
            if (byte < 32) {
                event->modifiers |= SIXEL_SCREEN_CONTROL;
                byte = byte == 0 ? '@' : byte <= 26 ? (unsigned char)('a' + byte - 1) : (unsigned char)(byte + 64);
            }
            event->data.text.utf8[0] = byte; event->data.text.length = 1;
        }
        consume(s, offset + 1); return 1;
    }
    if (p[offset] >= 0xc2 && p[offset] <= 0xdf) needed = 2;
    else if (p[offset] >= 0xe0 && p[offset] <= 0xef) needed = 3;
    else if (p[offset] >= 0xf0 && p[offset] <= 0xf4) needed = 4;
    else goto invalid_utf8;
    for (i = 1; i < needed && offset + i < length; ++i)
        if ((p[offset + i] & 0xc0) != 0x80) goto invalid_utf8;
    if (length - offset < needed) return 0;
    scalar = p[offset] & (needed == 2 ? 31u : needed == 3 ? 15u : 7u);
    for (i = 1; i < needed; ++i) scalar = (scalar << 6) | (p[offset + i] & 63u);
    if ((needed == 3 && scalar < 0x800) || (needed == 4 && scalar < 0x10000) ||
        scalar > 0x10ffff || (scalar >= 0xd800 && scalar <= 0xdfff)) goto invalid_utf8;
    event->type = SIXEL_SCREEN_EVENT_TEXT;
    memcpy(event->data.text.utf8, p + offset, needed); event->data.text.length = needed;
    consume(s, offset + needed); return 1;
invalid_utf8:
    event->type = SIXEL_SCREEN_EVENT_TEXT;
    memcpy(event->data.text.utf8, "\357\277\275", 3); event->data.text.length = 3;
    consume(s, offset + 1); return 1;
}

/* A completed canvas event is queued data: delivering it needs no tty I/O. */
static int canvas_event(sixel_screen_session *s, sixel_screen_event *event)
{
    if (s->canvas_event_pending) {
        memset(event, 0, sizeof(*event)); event->type = SIXEL_SCREEN_EVENT_RESIZE;
        event->data.resize.columns = s->visible_caps.columns;
        event->data.resize.rows = s->visible_caps.rows;
        event->data.resize.pixel_width = s->visible_caps.canvas_width;
        event->data.resize.pixel_height = s->visible_caps.canvas_height;
        event->data.resize.canvas_changed = 1;
        s->canvas_event_pending = 0;
        s->local_columns = s->visible_caps.columns; s->local_rows = s->visible_caps.rows;
        s->local_width = s->visible_caps.canvas_width; s->local_height = s->visible_caps.canvas_height;
        return 1;
    }
    return 0;
}

static sixel_screen_result size_event(sixel_screen_session *s, sixel_screen_event *event)
{
    struct winsize size;
    if (canvas_event(s, event)) return SIXEL_SCREEN_OK;
    if (ioctl(s->input_fd, TIOCGWINSZ, &size) != 0)
        return errno == EIO || errno == ENXIO || errno == ENODEV ?
            SIXEL_SCREEN_DISCONNECTED : SIXEL_SCREEN_IO_ERROR;
    if (s->local_columns == size.ws_col && s->local_rows == size.ws_row &&
        s->local_width == size.ws_xpixel && s->local_height == size.ws_ypixel)
        return SIXEL_SCREEN_TIMEOUT;
    /* A plain receiver can discard pixels on shrink, even if the terminal
     * returns to the previous geometry before the next presentation. */
    if (!(s->caps.features & (SIXEL_SCREEN_RGB24 | SIXEL_SCREEN_LIVE_RESIZE))) {
        free(s->plain_previous);
        s->plain_previous = NULL;
    }
    s->local_columns = size.ws_col; s->local_rows = size.ws_row;
    s->local_width = size.ws_xpixel; s->local_height = size.ws_ypixel;
    memset(event, 0, sizeof(*event)); event->type = SIXEL_SCREEN_EVENT_RESIZE;
    event->data.resize.columns = s->local_columns; event->data.resize.rows = s->local_rows;
    event->data.resize.pixel_width = s->local_width; event->data.resize.pixel_height = s->local_height;
    /* Local requests are reported even when invalid, fixed-canvas or blocked
     * behind an old packet. Completed canvas changes use the separate event above. */
    event->data.resize.canvas_changed = 0;
    return SIXEL_SCREEN_OK;
}

sixel_screen_result sixel_screen_poll_event(sixel_screen_session *s,
                                           int timeout_ms, sixel_screen_event *out)
{
    sixel_screen_event event;
    sixel_screen_result result;
    int64_t now, deadline, next_size;
    size_t budget = 8192;
    if (!s || !out || timeout_ms < 0) return SIXEL_SCREEN_INVALID_ARGUMENT;
    for (;;) {
        int parsed = next_event(s, &event);
        if (parsed > 0) { *out = event; return SIXEL_SCREEN_OK; }
        if (parsed == 0) break;
    }
    if (canvas_event(s, &event)) { *out = event; return SIXEL_SCREEN_OK; }
    result = ss_ack_pump(s, 0);
    if (canvas_event(s, &event)) { *out = event; return SIXEL_SCREEN_OK; }
    if (result != SIXEL_SCREEN_OK && result != SIXEL_SCREEN_TIMEOUT) return result;
    now = ss_now_ms();
    if (now < 0) return SIXEL_SCREEN_IO_ERROR;
    deadline = timeout_ms ? now + timeout_ms : 0;
    /* A blocked frame/mode write must not steal the event poll's wait budget. */
    result = prepare_input(s, 0);
    if (result != SIXEL_SCREEN_OK && result != SIXEL_SCREEN_TIMEOUT) return result;
    next_size = now;
    for (;;) {
        int parsed = next_event(s, &event);
        int64_t wait_until;
        if (parsed > 0) { *out = event; return SIXEL_SCREEN_OK; }
        if (canvas_event(s, &event)) { *out = event; return SIXEL_SCREEN_OK; }
        result = ss_ack_pump(s, 0);
        if (canvas_event(s, &event)) { *out = event; return SIXEL_SCREEN_OK; }
        if (result != SIXEL_SCREEN_OK && result != SIXEL_SCREEN_TIMEOUT) return result;
        now = ss_now_ms();
        if (now < 0) return SIXEL_SCREEN_IO_ERROR;
        if (s->reader_state == SS_ESCAPE && now - s->escape_started >= SS_ESCAPE_DELAY_MS) {
            if (s->pending_length == sizeof(s->pending)) return SIXEL_SCREEN_NO_MEMORY;
            s->pending[s->pending_length++] = 27;
            s->standalone_escape[s->pending_length - 1] = 1;
            s->reader_state = SS_TEXT; s->sequence_length = 0;
            continue;
        }
        if (now >= next_size) {
            result = size_event(s, &event);
            if (result == SIXEL_SCREEN_OK) { *out = event; return result; }
            if (result != SIXEL_SCREEN_TIMEOUT) return result;
            next_size = now + 20;
        }
        if (!budget-- || (deadline && now >= deadline)) return SIXEL_SCREEN_TIMEOUT;
        if (parsed < 0) continue;
        wait_until = deadline && deadline < next_size ? deadline : next_size;
        if (s->reader_state == SS_ESCAPE && s->escape_started + SS_ESCAPE_DELAY_MS < wait_until)
            wait_until = s->escape_started + SS_ESCAPE_DELAY_MS;
        result = ss_session_read(s, deadline ? wait_until : 0);
        if (result == SIXEL_SCREEN_TIMEOUT) {
            if (!deadline) return result;
        } else if (result != SIXEL_SCREEN_OK) return result;
    }
}
