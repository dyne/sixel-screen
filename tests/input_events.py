# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Dyne.org foundation
# Designed, written and maintained by Denis Roio <jaromil@dyne.org>
"""Public event contract on real PTYs, with an independent wire peer."""
import fcntl
import json
import os
import select
import struct
import subprocess
import sys
import termios
import time

production, matrix = sys.argv[1:]
DA = b'\x1b[?63;4c'
QUERY = b'\x1b[=1s\x1b[c'
MODES = (b'\x1b[?1000$p\x1b[?1002$p\x1b[?1003$p\x1b[?1006$p\x1b[?1016$p'
         b'\x1b[?1003h\x1b[?1006h\x1b[?1016h\x1b[?1016$p')
cases = []
active = set()


class Peer:
    def __init__(self, executable=production, startup=b'', offer=False):
        self.master, self.slave = os.openpty()
        fcntl.ioctl(self.slave, termios.TIOCSWINSZ, struct.pack('HHHH', 24, 80, 640, 384))
        self.attributes = termios.tcgetattr(self.slave)
        self.flags = fcntl.fcntl(self.slave, fcntl.F_GETFL)
        self.process = subprocess.Popen([executable, str(self.slave)], pass_fds=(self.slave,),
                                        stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                        stderr=subprocess.PIPE, bufsize=0)
        active.add(self.process)
        self.startup, self.offer, self.executable = startup, offer, executable
        self.prior = {}
        self.primed = False

    def wire(self, length):
        data = b''
        deadline = time.monotonic() + 3
        while len(data) < length:
            assert select.select([self.master], [], [], max(0, deadline - time.monotonic()))[0], 'wire deadline'
            data += os.read(self.master, length - len(data))
        return data

    def line(self):
        data = b''
        deadline = time.monotonic() + 3
        fd = self.process.stdout.fileno()
        while not data.endswith(b'\n'):
            assert select.select([fd], [], [], max(0, deadline - time.monotonic()))[0], 'fixture deadline'
            byte = os.read(fd, 1)
            assert byte, ('fixture exited', data, self.process.stderr.read())
            data += byte
        return data.decode().strip()

    def send(self, data):
        deadline = time.monotonic() + 3
        while data:
            assert time.monotonic() < deadline
            if select.select([], [self.master], [], .1)[1]:
                n = os.write(self.master, data[:256])
                data = data[n:]

    def command(self, value):
        self.process.stdin.write((value + '\n').encode())

    def poll(self, timeout=0):
        self.command(f'p {timeout}')
        event = json.loads(self.line())
        if event['result'] != 0:
            assert event['unchanged'] == 1, event
        return event

    def prime(self, pixel=False, prior=None):
        assert self.poll()['result'] == 3
        assert self.wire(len(MODES)) == MODES
        self.primed = True
        self.prior = prior or {1000: 2, 1002: 2, 1003: 2, 1006: 2, 1016: 2 if pixel else 0}
        replies = b''.join(f'\x1b[?{mode};{self.prior[mode]}$y'.encode()
                           for mode in (1000, 1002, 1003, 1006, 1016))
        replies += f'\x1b[?1016;{1 if pixel else 0}$y'.encode()
        self.send(replies)
        assert self.poll()['result'] == 3

    def close(self, hungup=False, cancel=False):
        self.command('q')
        if not hungup:
            expected = b'\x18' if cancel else b''
            if self.primed:
                expected += b'\x1b[?1003l\x1b[?1002l\x1b[?1000l'
                expected += b''.join(f'\x1b[?{mode}h'.encode() for mode in (1000, 1002, 1003)
                                     if self.prior.get(mode) in (1, 3))
                expected += b''.join(f'\x1b[?{mode}{"h" if self.prior.get(mode) in (1, 3) else "l"}'.encode()
                                     for mode in (1006, 1016))
            if expected:
                assert self.wire(len(expected)) == expected
        assert self.line() == f'CLOSE {4 if hungup else 0} 1'
        assert self.process.wait(timeout=2) == 0
        assert fcntl.fcntl(self.slave, fcntl.F_GETFL) == self.flags
        if not hungup:
            assert termios.tcgetattr(self.slave) == self.attributes
            assert not select.select([self.master], [], [], 0)[0]

    def cleanup(self):
        if self.process.poll() is None:
            self.process.kill()
        self.process.communicate(timeout=2)
        active.discard(self.process)
        if self.master is not None:
            os.close(self.master)
        os.close(self.slave)


def run(name, function, **options):
    peer = Peer(**options)
    try:
        assert peer.wire(len(QUERY)) == QUERY
        peer.send(peer.startup + (b'\x1b[=1;31;96s' if peer.offer else b'') + DA)
        features = 23 if peer.offer else 0
        assert peer.line() == f'OPEN {features}'
        if peer.offer:
            expected = f'\x1b[=1;{features}s'.encode()
            assert peer.wire(len(expected)) == expected
        function(peer)
        cases.append(name)
        print('PASS', name)
    finally:
        peer.cleanup()


def text(peer, value, modifiers=0, timeout=0):
    event = peer.poll(timeout)
    assert event['result'] == 0 and event['type'] == 0 and event['text'] == value.hex() and event['modifiers'] == modifiers, event
    return event


def key(peer, code, modifiers=0, timeout=0):
    event = peer.poll(timeout)
    assert event['result'] == 0 and event['type'] == 1 and event['key'] == code and event['modifiers'] == modifiers, event
    return event


def idle_and_escape(peer):
    peer.prime()
    event = peer.poll(75)
    assert event['result'] == 3 and 60 <= event['elapsed'] < 250, event
    event = peer.poll(0)
    assert event['result'] == 3 and event['elapsed'] < 30, event
    peer.send(b'\x1b')
    assert peer.poll()['result'] == 3
    event = key(peer, 0, timeout=75)
    assert 15 <= event['elapsed'] < 150, event
    peer.send(b'\x1bz\x03\r\t\x7f')
    text(peer, b'z', 2)
    text(peer, b'c', 4)
    key(peer, 1); key(peer, 2); key(peer, 3)
    peer.close()


def utf8_and_feedback(peer):
    peer.prime()
    peer.send(b'\xc3\x1b[=42n')
    assert peer.poll()['result'] == 3
    peer.send(b'\xa9')
    text(peer, 'é'.encode())
    for data in (b'\xe2', b'\x82'):
        peer.send(data)
        assert peer.poll()['result'] == 3
    peer.send(b'\xac\xf0\x9f\x98\x80')
    text(peer, '€'.encode()); text(peer, '😀'.encode())
    # Fragmented protocol controls consume no application events.
    for byte in b'\x1b[=999999n\x1b[=42x':
        peer.send(bytes([byte]))
        assert peer.poll()['result'] == 3
    peer.send(b'\x1b[=0n\x1b[=1000000x\x1bPqhidden\x1b\\x')
    text(peer, b'x')
    assert peer.poll()['result'] == 3
    peer.close()


def keys(peer):
    peer.prime()
    reports = [(b'\x1b[A', 4, 0), (b'\x1b[B', 5, 0), (b'\x1b[C', 7, 0),
               (b'\x1b[D', 6, 0), (b'\x1b[1;5A', 4, 4), (b'\x1b[1;2D', 6, 1),
               (b'\x1b[1;3C', 7, 2), (b'\x1b[H', 8, 0), (b'\x1b[F', 9, 0),
               (b'\x1b[2~', 10, 0), (b'\x1b[3~', 11, 0), (b'\x1b[5~', 12, 0),
               (b'\x1b[6~', 13, 0), (b'\x1bOP', 14, 0), (b'\x1bOQ', 15, 0),
               (b'\x1bOR', 16, 0), (b'\x1bOS', 17, 0), (b'\x1b[15~', 18, 0),
               (b'\x1b[17~', 19, 0), (b'\x1b[18~', 20, 0), (b'\x1b[19~', 21, 0),
               (b'\x1b[20~', 22, 0), (b'\x1b[21~', 23, 0), (b'\x1b[23~', 24, 0),
               (b'\x1b[24;8~', 25, 7), (b'\x1b[Z', 2, 1)]
    for report, code, mods in reports:
        peer.send(report[:-1])
        assert peer.poll()['result'] == 3
        peer.send(report[-1:])
        key(peer, code, mods)
    peer.close()


def mice(peer, pixel=False):
    peer.prime(pixel=pixel)
    reports = [(b'\x1b[<0;2;3M', [0, int(pixel), 1, 2, 1, 0], 0),
               (b'\x1b[<0;2;3m', [1, int(pixel), 1, 2, 1, 0], 0),
               (b'\x1b[<35;4;5M', [2, int(pixel), 3, 4, 0, 0], 0),
               (b'\x1b[<32;4;5M', [2, int(pixel), 3, 4, 1, 0], 0),
               (b'\x1b[<64;10;20M', [3, int(pixel), 9, 19, 0, 1], 0),
               (b'\x1b[<65;10;20M', [3, int(pixel), 9, 19, 0, -1], 0),
               (b'\x1b[<28;640;384M', [0, int(pixel), 639, 383, 1, 0], 7)]
    for report, expected, mods in reports:
        peer.send(report[:-1]); assert peer.poll()['result'] == 3
        peer.send(report[-1:]); event = peer.poll()
        assert event['result'] == 0 and event['type'] == 2 and event['mouse'] == expected and event['modifiers'] == mods, event
    peer.close()


def startup_escape_boundary(peer):
    key(peer, 0)
    text(peer, b'x')
    peer.close()


def malformed(peer):
    peer.prime()
    peer.send(b'\xff\xc0\xaf')
    for _ in range(3): text(peer, b'\xef\xbf\xbd')
    peer.send(b'\x1b[<0;0;1M\x1b[<66;1;1M\x1b[<128;1;1M'
              b'\x1b[<0;99999999999999999999999999999999;1M'
              b'\x1b[999~\x1b[' + b'0' * 1024 + b'cQ')
    text(peer, b'Q')
    assert peer.poll()['result'] == 3
    peer.close()


def resize(peer):
    peer.prime()
    # A size change is visible to an idle poll even with no submitted frames.
    peer.command('p 300')
    time.sleep(.025)
    fcntl.ioctl(peer.slave, termios.TIOCSWINSZ, struct.pack('HHHH', 30, 100, 800, 480))
    event = json.loads(peer.line())
    assert event['result'] == 0 and event['type'] == 3 and event['resize'] == [100, 30, 800, 480, 0], event
    assert 15 <= event['elapsed'] < 200
    fcntl.ioctl(peer.slave, termios.TIOCSWINSZ, struct.pack('HHHH', 31, 101, 800, 480))
    event = peer.poll()
    assert event['resize'] == [101, 31, 800, 480, 0], event
    peer.command('g')
    features = 23
    assert peer.line() == f'CAPS {features} 640 384 80 24'
    assert peer.poll()['result'] == 3
    peer.close()


def retained_queue(peer):
    peer.command('b 7000')
    assert peer.line() == 'BULK 7000'
    peer.close()


def stream_pressure(peer):
    peer.prime()
    peer.command('b 12000')
    peer.send(b'Q' * 12000)
    assert peer.line() == 'BULK 12000'
    assert peer.poll()['result'] == 3
    peer.close()


def output_backpressure(peer):
    peer.command('w')
    parts = peer.line().split()
    assert parts[0:2] == ['WRITE', '3'] and 0 < int(parts[2]) < 262144, parts
    peer.send(b'x')
    event = text(peer, b'x')
    assert event['elapsed'] < 50, event
    prefix = peer.wire(int(parts[2]))
    assert prefix == b'\x1bPq' + b'A' * (int(parts[2]) - 3)
    peer.close(cancel=True)


def restore_reported_modes(peer):
    peer.prime(pixel=True, prior={1000: 1, 1002: 2, 1003: 2, 1006: 1, 1016: 1})
    # Later unsolicited reports change no saved restoration value. Repeated
    # pixel responses use bounded first-response state rather than a counter.
    peer.send(b'\x1b[?1000;2$y\x1b[?1006;2$y' + b'\x1b[?1016;1$y' * 100)
    assert peer.poll()['result'] == 3
    peer.close()


def disconnect(peer):
    peer.prime()
    os.close(peer.master); peer.master = None
    event = peer.poll(100)
    assert event['result'] == 6, event
    peer.close(hungup=True)


def retained_before_disconnect(peer):
    os.close(peer.master); peer.master = None
    text(peer, b'x')
    assert peer.poll()['result'] == 6
    peer.close(hungup=True)


def unanswered_mouse_queries(peer):
    assert peer.poll()['result'] == 3
    assert peer.wire(len(MODES)) == MODES
    peer.primed = True
    # No DECRPM answer: cell coordinates remain the conservative default,
    # and close resets each mode whose prior value could not be established.
    peer.send(b'\x1b[<0;2;3M')
    event = peer.poll()
    assert event['mouse'] == [0, 0, 1, 2, 1, 0], event
    peer.close()


try:
    run('idle-deadline-zero-poll-and-escape', idle_and_escape)
    for executable in (production, matrix):
        label = 'production' if executable == production else 'candidate'
        run(label + '-utf8-and-internal-feedback', utf8_and_feedback, executable=executable, offer=True)
        run(label + '-idle-local-resize', resize, executable=executable, offer=True)
    run('fragmented-named-keys-and-modifiers', keys)
    run('sgr-cell-mouse', mice)
    run('sgr-pixel-mouse', lambda peer: mice(peer, pixel=True))
    run('startup-escape-ack-key-boundary', startup_escape_boundary, startup=b'\x1b\x1b[=42nx')
    run('malformed-input-and-parser-bounds', malformed)
    run('retained-startup-queue', retained_queue, startup=b'Q' * 7000)
    run('stream-queue-pressure', stream_pressure)
    run('event-during-output-backpressure', output_backpressure)
    run('restore-reported-mouse-modes', restore_reported_modes)
    run('disconnect-status', disconnect)
    run('retained-events-before-disconnect', retained_before_disconnect, startup=b'x')
    run('ack-retained-events-before-disconnect', retained_before_disconnect, startup=b'x', offer=True)
    run('unanswered-mouse-query-fallback', unanswered_mouse_queries)
finally:
    assert not active, 'unsettled fixture processes'
print(f'input_events: {len(cases)} executed, {len(cases)} passed, 0 failed, 0 skipped; 0 held operations')
