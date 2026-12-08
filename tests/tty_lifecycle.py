# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Dyne.org foundation
# Designed, written and maintained by Denis Roio <jaromil@dyne.org>
"""Real PTY lifecycle/transport tests, without the later public event parser."""
import fcntl
import os
import select
import signal
import struct
import subprocess
import sys
import termios
import time

executable = sys.argv[1]
DA = b'\x1b[?63;4c'
QUERY = b'\x1b[=1s\x1b[c'
cases = []
active = set()


def readable(fd, timeout=2):
    assert select.select([fd], [], [], timeout)[0], 'bounded read expired'


class Peer:
    def __init__(self, timeout=500, nonblocking=False):
        self.master, self.slave = os.openpty()
        fcntl.ioctl(self.slave, termios.TIOCSWINSZ, struct.pack('HHHH', 24, 80, 640, 384))
        self.attributes = termios.tcgetattr(self.slave)
        if nonblocking:
            fcntl.fcntl(self.slave, fcntl.F_SETFL, fcntl.fcntl(self.slave, fcntl.F_GETFL) | os.O_NONBLOCK)
        self.flags = fcntl.fcntl(self.slave, fcntl.F_GETFL)
        self.process = subprocess.Popen([executable, str(self.slave), str(timeout)],
                                        pass_fds=(self.slave,), stdin=subprocess.PIPE,
                                        stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                        bufsize=0)
        active.add(self.process)

    def wire(self, length):
        output = b''
        deadline = time.monotonic() + 3
        while len(output) < length:
            readable(self.master, max(0, deadline - time.monotonic()))
            output += os.read(self.master, length - len(output))
        return output

    def line(self):
        output = b''
        deadline = time.monotonic() + 3
        fd = self.process.stdout.fileno()
        while not output.endswith(b'\n'):
            readable(fd, max(0, deadline - time.monotonic()))
            byte = os.read(fd, 1)
            assert byte, ('unexpected fixture exit', output, self.process.stderr.read())
            output += byte
        return output.decode().strip()

    def send(self, data):
        deadline = time.monotonic() + 3
        while data:
            assert time.monotonic() < deadline
            ready = select.select([], [self.master], [], .1)[1]
            if ready:
                # A bounded chunk avoids blocking the harness while the child
                # applies queue pressure. Tests never leave a held writer.
                n = os.write(self.master, data[:256])
                data = data[n:]

    def command(self, value):
        self.process.stdin.write(value.encode())

    def check_restored(self, hungup=False):
        assert fcntl.fcntl(self.slave, fcntl.F_GETFL) == self.flags
        assert fcntl.fcntl(self.slave, fcntl.F_GETFD) >= 0
        if not hungup:
            assert termios.tcgetattr(self.slave) == self.attributes

    def close(self, expected=0, hungup=False):
        self.command('c')
        assert self.line() == f'CLOSE {expected} 1 1'
        assert self.process.wait(timeout=2) == 0
        self.check_restored(hungup)

    def cleanup(self):
        if self.process.poll() is None:
            self.process.kill()
        self.process.communicate(timeout=2)
        active.discard(self.process)
        if self.master is not None:
            os.close(self.master)
        os.close(self.slave)


def pending(line, label, expected, result=0, ack=0, nak=0):
    parts = line.split(' ')
    assert parts[0] == label and int(parts[1]) == result, line
    assert int(parts[2]) == len(expected) and parts[3] == expected.hex(), line
    assert list(map(int, parts[4:6])) == [ack, nak], line
    return int(parts[6])


def run(name, function, **options):
    peer = Peer(**options)
    try:
        assert peer.wire(len(QUERY)) == QUERY
        function(peer)
        cases.append(name)
        print('PASS', name)
    finally:
        peer.cleanup()


def startup_order(peer):
    text = b'a\x1b[A\xc3\xa9\x1bb'
    peer.send(b'a\x1b[A\xc3\xa9\x1b' + b'\x1b[=1;31;96s' + b'b' + DA)
    pending(peer.line(), 'OPEN', text)
    assert peer.wire(8) == b'\x1b[=1;23s'
    # Late feedback/replies and unsupported DCS/OSC payloads stay internal.
    peer.command('r')
    peer.send(b'c\x1b[=12n\x1b[=13x\x1b[?63;4c\x1b[4;384;640t'
              b'\x1bPqhidden\x1b\\\x1b]title\x07d\x1b[<0;2;3M')
    pending(peer.line(), 'READ', text + b'cd\x1b[<0;2;3M', result=3, ack=12, nak=13)
    peer.close()


def escape_before_da(peer):
    peer.send(b'\x1b' + DA)
    pending(peer.line(), 'OPEN', b'\x1b')
    peer.close()


def fragmented_and_interrupted(peer):
    for byte in b'k\x1b[=1;31;96s' + b'\x1b[A' + DA:
        os.kill(peer.process.pid, signal.SIGUSR1)
        peer.send(bytes([byte]))
        time.sleep(.001)
    interruptions = pending(peer.line(), 'OPEN', b'k\x1b[A')
    assert interruptions > 0
    assert peer.wire(8) == b'\x1b[=1;23s'
    peer.command('r')
    for byte in b'z\x1b[=999999n\x1b[=42x':
        peer.send(bytes([byte]))
        time.sleep(.001)
    pending(peer.line(), 'READ', b'k\x1b[Az', result=3, ack=999999, nak=42)
    peer.close()


def cancelled_and_overlong(peer):
    peer.send(b'\x1b[' + b'0' * 1024 + b'c'
              b'\x1bPignored' + b'X' * 4096 + b'\x18'
              b'\x1b[=1;31\x1a' + b'ok' + DA)
    pending(peer.line(), 'OPEN', b'ok')
    peer.close()


def failed_open(peer):
    peer.send(b'consumed\x1b[?63;1c')
    assert peer.line() == 'FAIL 2 0 1'
    assert peer.process.wait(timeout=2) == 0
    peer.check_restored()


def timed_out_open(peer):
    for _ in range(5):
        os.kill(peer.process.pid, signal.SIGUSR1)
        time.sleep(.01)
    parts = peer.line().split()
    assert parts[0:2] == ['FAIL', '3'] and int(parts[2]) > 0 and parts[3] == '1', parts
    assert peer.process.wait(timeout=2) == 0
    peer.check_restored()


def queue_pressure(peer):
    peer.send(DA)
    pending(peer.line(), 'OPEN', b'')
    payload = b'Q' * 8200
    peer.command('r')
    peer.send(payload)
    first = peer.line()
    parts = first.split(' ')
    first_length = int(parts[2])
    assert first_length > 0 and first_length < len(payload)
    pending(first, 'READ', b'Q' * first_length, result=5)
    peer.command('d')
    pending(peer.line(), 'DRAIN', b'Q' * first_length)
    peer.command('r')
    pending(peer.line(), 'READ', payload[first_length:], result=3)
    peer.close()


def backpressure(peer, cancel=False, hangup=False):
    peer.send(DA)
    pending(peer.line(), 'OPEN', b'')
    peer.command('w')
    # Do not drain until the writer proves it retained an incomplete packet.
    parts = peer.line().split()
    assert parts[0:3] == ['WRITE', '3', '262144'], parts
    offset = int(parts[3])
    assert 0 < offset < 262144, parts
    if hangup:
        os.close(peer.master)
        peer.master = None
        peer.command('f')
        assert peer.line().split()[0:2] == ['FLUSH', '6']
        peer.command('f')
        assert peer.line().split()[0:2] == ['FLUSH', '6']
        peer.close(expected=4, hungup=True)
    elif cancel:
        prefix = peer.wire(offset)
        assert prefix == b'\x1bPq' + b'A' * (offset - 3)
        peer.command('c')
        assert peer.wire(1) == b'\x18'
        assert peer.line() == 'CLOSE 0 1 1'
        assert peer.process.wait(timeout=2) == 0
        peer.check_restored()
    else:
        peer.command('f')
        os.kill(peer.process.pid, signal.SIGUSR1)
        wire = peer.wire(262144 + 8)
        assert wire == b'\x1bPq' + b'A' * (262144 - 5) + b'\x1b\\' + b'\x1bPqBBB\x1b\\'
        parts = peer.line().split()
        assert parts[0:2] == ['FLUSH', '0'] and int(parts[2]) > 0, parts
        peer.close()


def hangup_open(peer):
    os.close(peer.master)
    peer.master = None
    parts = peer.line().split()
    assert parts[0] == 'FAIL' and int(parts[1]) in (4, 6), parts
    assert parts[3] == '1'
    assert peer.process.wait(timeout=2) == 0
    peer.check_restored(hungup=True)


def hangup_active(peer):
    peer.send(DA)
    pending(peer.line(), 'OPEN', b'')
    os.close(peer.master)
    peer.master = None
    peer.command('h')
    parts = peer.line().split()
    assert parts[0] == 'READ' and int(parts[1]) in (4, 6), parts
    peer.close(expected=4, hungup=True)


try:
    run('startup-input-order-and-internal-routing', startup_order)
    run('escape-immediately-before-da', escape_before_da)
    run('fragmented-input-replies-and-eintr', fragmented_and_interrupted)
    run('bounded-controls-and-cancellation', cancelled_and_overlong)
    run('failed-open-restoration', failed_open)
    run('timed-out-open-restoration-and-eintr', timed_out_open, timeout=120)
    run('preexisting-nonblocking-flags', escape_before_da, nonblocking=True)
    run('queue-pressure-retains-unread-input', queue_pressure)
    run('partial-write-owned-suffix-and-packet-order', backpressure)
    run('partial-write-cancellation-on-close', lambda peer: backpressure(peer, cancel=True))
    run('partial-write-hangup-and-poisoned-writer', lambda peer: backpressure(peer, hangup=True))
    run('hangup-during-open', hangup_open)
    run('hangup-during-active-read', hangup_active)
finally:
    # Every process is settled by its owning fixture even on assertion failure.
    assert not active, 'unsettled fixture processes'
print(f'tty_lifecycle: {len(cases)} executed, {len(cases)} passed, 0 failed, 0 skipped; 0 held operations')
