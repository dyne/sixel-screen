/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Dyne.org foundation
 * Designed, written and maintained by Denis Roio <jaromil@dyne.org>
 */
#include "session.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int64_t clock_ms;
int64_t ss_test_ack_now_ms(void) { return clock_ms; }

static void drain(int fd)
{
    char bytes[4096];
    while (read(fd, bytes, sizeof(bytes)) > 0) {}
    assert(errno == EAGAIN || errno == EWOULDBLOCK);
}

int main(void)
{
    sixel_screen_session s = {0};
    const char packet[] = "\033Pq?\033\\";
    int fds[2];
    char bytes[4096];
    assert(pipe(fds) == 0);
    assert(fcntl(fds[0], F_SETFL, O_NONBLOCK) == 0);
    assert(fcntl(fds[1], F_SETFL, O_NONBLOCK) == 0);
    s.output_fd = fds[1]; s.caps.features = SIXEL_SCREEN_ACK;
    s.next_frame_id = 999999;
    clock_ms = 100;
    assert(ss_frame_write(&s, packet, sizeof(packet)-1, 0) == SIXEL_SCREEN_OK);
    assert(s.outstanding_count == 1 && s.outstanding[0].id == 999999 &&
           s.outstanding[0].written_at == 100 && s.next_frame_id == 1);
    clock_ms = 200;
    assert(ss_frame_write(&s, packet, sizeof(packet)-1, 0) == SIXEL_SCREEN_OK);
    assert(s.outstanding_count == 2 && s.outstanding[1].id == 1);
    assert(ss_frame_write(&s, packet, sizeof(packet)-1, 0) == SIXEL_SCREEN_TIMEOUT);
    assert(s.next_frame_id == 2 && s.output_length == 0);
    ss_ack_feedback(&s, 2, 0); ss_ack_feedback(&s, 999998, 0);
    ss_ack_feedback(&s, 1, 1); /* NAK is internal but invalid without scroll. */
    assert(s.outstanding_count == 2);
    ss_ack_feedback(&s, 999999, 0);
    assert(s.outstanding_count == 1 && !s.ack_history_valid);
    ss_ack_feedback(&s, 1, 0);
    assert(s.outstanding_count == 0 && s.ack_history_valid);
    ss_ack_feedback(&s, 999999, 0); ss_ack_feedback(&s, 1, 0);
    assert(s.outstanding_count == 0 && s.ack_history_valid);
    drain(fds[0]);

    /* A blocked, started packet owns a slot but has no ACK deadline yet. */
    memset(bytes, 'F', sizeof(bytes));
    while (write(fds[1], bytes, sizeof(bytes)) > 0) {}
    assert(errno == EAGAIN || errno == EWOULDBLOCK);
    clock_ms = 1000;
    assert(ss_frame_write(&s, packet, sizeof(packet)-1, 0) == SIXEL_SCREEN_TIMEOUT);
    assert(s.output_frame_id == 2 && !s.outstanding_count && s.output_length);
    clock_ms = 9000;
    assert(ss_ack_pump(&s, 0) == SIXEL_SCREEN_TIMEOUT);
    ss_ack_feedback(&s, 2, 0);
    assert(!s.outstanding_count && s.output_frame_id == 2);
    drain(fds[0]);
    assert(ss_session_flush(&s, 0) == SIXEL_SCREEN_OK);
    assert(s.outstanding_count == 1 && s.outstanding[0].written_at == 9000);
    s.plain_previous = malloc(1); s.rgb_previous = malloc(1);
    assert(s.plain_previous && s.rgb_previous);
    clock_ms = 11999;
    ss_ack_feedback(&s, 1, 0);
    assert(s.outstanding_count == 1 && s.plain_previous && s.rgb_previous);
    clock_ms = 12000;
    ss_ack_feedback(&s, 2, 0); /* Expiry wins over stale feedback at boundary. */
    assert(s.outstanding_count == 0 && !s.ack_history_valid &&
           !s.plain_previous && !s.rgb_previous);
    drain(fds[0]);
    close(fds[0]); close(fds[1]);
    puts("plus_ack_clock: 4 scenarios passed; window<=2; exact 2999/3000 ms expiry; 0 held operations");
    return 0;
}
