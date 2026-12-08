# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Dyne.org foundation
# Designed, written and maintained by Denis Roio <jaromil@dyne.org>
"""Independent PTY receiver for numbered SIXEL and RGB24 frame pacing."""
import base64
import fcntl
import json
import os
from pathlib import Path
import re
import select
import struct
import subprocess
import sys
import termios
import time
import zlib
sys.dont_write_bytecode = True
from plain_decode import decode

presenter, clock_test, artifact_dir = sys.argv[1:]
artifacts = Path(artifact_dir)
artifacts.mkdir(exist_ok=True)
results = []
active = set()


class Peer:
    def __init__(self, offer=5, width=8, height=6):
        self.master, self.slave = os.openpty()
        self.width, self.height, self.offer = width, height, offer
        fcntl.ioctl(self.slave, termios.TIOCSWINSZ,
                    struct.pack('HHHH', 1, 1, width, height))
        self.before = termios.tcgetattr(self.slave)
        self.flags = fcntl.fcntl(self.slave, fcntl.F_GETFL)
        self.process = subprocess.Popen([presenter, str(self.slave)],
            pass_fds=(self.slave,), stdin=subprocess.PIPE, stdout=subprocess.PIPE,
            stderr=subprocess.PIPE, bufsize=0)
        active.add(self.process)
        self.wire = bytearray()
        self.states = []
        self.mode_replies = 0
        deadline = time.monotonic() + 2
        while b'\x1b[c' not in self.wire:
            assert time.monotonic() < deadline
            if select.select([self.master], [], [], .01)[0]: self.drain()
        assert self.wire == b'\x1b[=1s\x1b[c'
        self.send(f'\x1b[=1;{offer};96s\x1b[?63;4c'.encode())
        assert self.line() == f'OPEN {offer}\n'.encode()

    def drain(self):
        while self.master is not None and select.select([self.master], [], [], 0)[0]:
            self.wire.extend(os.read(self.master, 65536))
        count = self.wire.count(b'\x1b[?80$p')
        while self.master is not None and self.mode_replies < count:
            self.send(b'\x1b[?80;2$y')
            self.mode_replies += 1

    def send(self, data):
        assert os.write(self.master, data) == len(data)

    def command(self, value):
        self.process.stdin.write((value+'\n').encode())

    def line(self, drain=True):
        line = b''
        deadline = time.monotonic() + 6
        while not line.endswith(b'\n'):
            assert time.monotonic() < deadline, 'fixture deadline'
            fds = [self.process.stdout]
            if drain and self.master is not None: fds.append(self.master)
            ready = select.select(fds, [], [], .01)[0]
            if self.master in ready: self.drain()
            if self.process.stdout in ready:
                byte = os.read(self.process.stdout.fileno(), 1)
                assert byte, (line, self.process.poll(), self.process.stderr.read())
                line += byte
        if drain and self.master is not None: self.drain()
        return line

    def call(self, command, drain=True):
        self.command(command)
        state = json.loads(self.line(drain))
        assert state['count'] + bool(state['inflight']) <= 2, state
        assert state['pending'] <= 4096*4096*3, state
        assert state['packet'] <= 128*1024*1024+24, state
        self.states.append(state)
        return state

    def submit(self, seed, width=None, height=None, drain=True):
        return self.call(f's {seed} {width or self.width} {height or self.height}', drain)

    def poll(self, timeout=0, drain=True):
        return self.call(f'p {timeout}', drain)

    def images(self, seeds):
        wire = bytes(self.wire)
        packets = re.findall(rb'(\x1bP[^\x1b]*\x1b\\)\x1b\[=(\d+)n', wire)
        assert len(packets) == len(seeds), (len(packets), len(seeds))
        assert len(re.findall(rb'\x1bP', wire)) == len(packets), 'unfinished or spliced frame'
        canvas = bytearray(self.width*self.height*3)
        rectangles, ids = [], []
        for (packet, marker), seed in zip(packets, seeds):
            ids.append(int(marker))
            if self.offer & 1:
                match = re.fullmatch(rb'\x1bP=1;(\d+);(\d+);(\d+);(\d+);(\d+)r([A-Za-z0-9+/]+)\x1b\\', packet)
                assert match
                x, y, w, h, count = map(int, match.groups()[:5])
                payload = match[6]
                compressed = base64.b64decode(payload+b'='*(-len(payload)%4), validate=True)
                assert len(compressed) == count
                assert base64.b64encode(compressed).rstrip(b'=') == payload
                decoder = zlib.decompressobj()
                pixels = decoder.decompress(compressed, w*h*3+1)
                assert decoder.eof and not decoder.unused_data and not decoder.unconsumed_tail
                assert len(pixels) == w*h*3 and x+w <= self.width and y+h <= self.height
                for row in range(h):
                    at = ((y+row)*self.width+x)*3
                    canvas[at:at+w*3] = pixels[row*w*3:(row+1)*w*3]
                rectangles.append([x, y, w, h])
            else:
                width, height, pixels = decode(packet)
                assert (width, height) == (self.width, self.height)
                canvas[:] = pixels
                rectangles.append([0, 0, width, height])
            expected = bytearray()
            for y in range(self.height):
                for x in range(self.width):
                    v = y*self.width+x+1+seed*7919
                    v = (v ^ (v << 13)) & 0xffffffff
                    v ^= v >> 17
                    v = (v ^ (v << 5)) & 0xffffffff
                    expected.extend((v & 255, (v >> 8) & 255, (v >> 16) & 255)
                        if self.offer & 1 else tuple(255 if v & bit else 0 for bit in (1, 2, 4)))
            assert len(canvas) == len(expected)
            assert max(abs(a-b) for a,b in zip(canvas, expected)) <= (0 if self.offer & 1 else 8), seed
        return ids, rectangles

    def close(self):
        self.command('q')
        assert self.line() == (b'CLOSE 0\n' if self.master is not None else b'CLOSE 4\n')
        assert self.process.wait(timeout=2) == 0
        if self.master is not None:
            assert termios.tcgetattr(self.slave) == self.before
            assert fcntl.fcntl(self.slave, fcntl.F_GETFL) == self.flags

    def cleanup(self):
        if self.process.poll() is None: self.process.kill()
        self.process.communicate(timeout=2)
        active.discard(self.process)
        if self.master is not None: os.close(self.master)
        os.close(self.slave)


def run(name, function, **options):
    peer = Peer(**options)
    try:
        details = function(peer)
        peer.close()
        (artifacts/(name+'.wire')).write_bytes(peer.wire)
        (artifacts/(name+'.states.json')).write_text(json.dumps(peer.states, indent=2)+'\n')
        results.append(dict(name=name, failures=0, bytes=len(peer.wire), **details))
    finally:
        peer.cleanup()


def bounded_latest(peer):
    assert peer.submit(1)['count'] == 1
    assert peer.submit(2)['count'] == 2
    for seed in range(3, 31):
        state = peer.submit(seed)
        assert state['result'] == 0 and state['count'] == 2 and state['pending'] == peer.width*peer.height*3
        assert state['next'] == 3
    # A cumulative ACK, a now stale older ACK and a non-scroll NAK are routed
    # in arrival order. Only polling drives the final owned image from here.
    peer.send(b'\x1b[=2n\x1b[=1n\x1b[=2x')
    state = peer.poll(50)
    assert state['count'] == 1 and state['written'] == 3 and not state['pending'], state
    peer.send(b'\x1b[=2n\x1b[=2n\x1b[=999999n')
    assert peer.poll(20)['count'] == 1
    peer.send(b'\x1b[=3n')
    state = peer.poll(20)
    assert state['count'] == 0 and state['history'] == 1
    assert peer.submit(30)['next'] == 4, 'identical acknowledged frame was resent'
    ids, rectangles = peer.images([1, 2, 30])
    assert ids == [1, 2, 3]
    return dict(frames=3, ids=ids, rectangles=rectangles, submissions=31)


def missing(peer):
    peer.submit(1); peer.submit(2)
    assert peer.submit(3)['pending']
    state = peer.poll(3100)
    assert state['written'] == 3 and not state['pending'], state
    peer.send(b'\x1b[=1n\x1b[=2n')
    state = peer.poll(20)
    assert state['count'] == 1 and not state['history'], state
    ids, rectangles = peer.images([1, 2, 3])
    assert ids == [1, 2, 3] and rectangles[2] == [0, 0, peer.width, peer.height]
    return dict(frames=3, ids=ids, rectangles=rectangles)


def wrap(peer):
    peer.call('n 999999')
    peer.submit(1); peer.submit(2)
    peer.send(b'\x1b[=1n\x1b[=999999n')
    assert peer.poll(30)['count'] == 0
    peer.submit(3)
    ids, rectangles = peer.images([1, 2, 3])
    assert ids == [999999, 1, 2]
    return dict(frames=3, ids=ids, rectangles=rectangles)


def stalled(peer):
    state = peer.submit(1, drain=False)
    assert state['result'] == 3 and state['inflight'] == 1 and state['count'] == 0
    assert 0 < state['offset'] < state['packet'], state
    peer.send(b'\x1b[=1n') # Marker not yet complete; feedback is stale.
    for seed in range(2, 11):
        started = time.monotonic()
        state = peer.submit(seed, drain=False)
        assert time.monotonic()-started < .3, 'queued submission blocked on suffix'
        assert state['result'] == 0 and state['inflight'] == 1 and state['count'] == 0
        assert state['pending'] == peer.width*peer.height*3 and state['next'] == 2
    deadline = time.monotonic() + 3
    while True:
        state = peer.poll(100)
        if state['written'] == 2 and not state['inflight'] and not state['pending']: break
        assert time.monotonic() < deadline, ('poll-only recovery deadline', state)
    assert state['written'] == 2 and not state['inflight'] and not state['pending'], state
    assert state['count'] == 2, 'premature feedback acknowledged incomplete packet'
    peer.send(b'\x1b[=2n')
    assert peer.poll(20)['count'] == 0
    ids, rectangles = peer.images([1, 10])
    assert ids == [1, 2]
    return dict(frames=2, ids=ids, rectangles=rectangles, submissions=10)


def source_bound(peer):
    peer.submit(1); peer.submit(2)
    state = peer.submit(3, 4097, 1)
    assert (state['pw'], state['ph'], state['pending']) == (4096, 1, 4096*3)
    state = peer.submit(4, 1, 4097)
    assert (state['pw'], state['ph'], state['pending']) == (1, 4096, 4096*3)
    state = peer.submit(5, 4097, 4097)
    assert (state['pw'], state['ph'], state['pending']) == (4096, 4096, 4096*4096*3)
    return dict(frames=2, maxPendingBytes=state['pending'])


def queued_before_disconnect(peer):
    peer.send(b'x')
    state = peer.submit(1, drain=False)
    assert state['result'] == 3 and state['inflight'] == 1
    os.close(peer.master); peer.master = None
    state = peer.poll()
    assert state['result'] == 0 and state['type'] == 0 and state['text'] == ord('x'), state
    assert peer.poll()['result'] == 6
    return dict(frames=0, incompletePacket=True, queuedEvents=1)


clock = subprocess.run([clock_test], capture_output=True, timeout=3)
(artifacts/'clock.log').write_bytes(clock.stdout+clock.stderr)
assert clock.returncode == 0, clock.stderr
print(clock.stdout.decode().strip())
try:
    for offer in (4, 5):
        run(f'latest-{offer}', bounded_latest, offer=offer)
        run(f'stalled-{offer}', stalled, offer=offer, width=256, height=256)
    run('missing-ack', missing)
    run('wrap', wrap)
    run('source-bound', source_bound)
    run('queued-before-disconnect', queued_before_disconnect, width=256, height=256)
finally:
    assert not active, 'unsettled fixture processes'
(artifacts/'summary.json').write_text(json.dumps(results, indent=2)+'\n')
print(f'plus_ack: {len(results)} PTY cases, {sum(x["frames"] for x in results)} complete frames, 0 failures; 0 held operations')
