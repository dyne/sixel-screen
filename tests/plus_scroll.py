# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Dyne.org foundation
# Designed, written and maintained by Denis Roio <jaromil@dyne.org>
"""Independent staged-canvas receiver and real PTY scroll/recovery fixtures."""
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

presenter, artifact_dir = sys.argv[1:]
artifacts = Path(artifact_dir)
artifacts.mkdir(exist_ok=True)
results = []
active = set()


def pattern(width, height, seed=0):
    data = bytearray()
    for y in range(height):
        for x in range(width):
            v = y*width+x+1+seed*7919
            v = (v ^ (v << 13)) & 0xffffffff
            v ^= v >> 17
            v = (v ^ (v << 5)) & 0xffffffff
            data.extend((v & 255, (v >> 8) & 255, (v >> 16) & 255))
    return data


def shift(previous, width, height, delta, seed):
    data = pattern(width, height, seed)
    for y in range(height):
        source = y+delta
        if 0 <= source < height:
            data[y*width*3:(y+1)*width*3] = previous[source*width*3:(source+1)*width*3]
    return data


class Peer:
    def __init__(self, name, offer=7, width=64, height=48):
        self.name, self.offer, self.width, self.height = name, offer, width, height
        self.master, self.slave = os.openpty()
        fcntl.ioctl(self.slave, termios.TIOCSWINSZ, struct.pack('HHHH', 1, 1, width, height))
        self.before = termios.tcgetattr(self.slave)
        self.flags = fcntl.fcntl(self.slave, fcntl.F_GETFL)
        self.process = subprocess.Popen([presenter, str(self.slave), str(width), str(height)],
            pass_fds=(self.slave,), stdin=subprocess.PIPE, stdout=subprocess.PIPE,
            stderr=subprocess.PIPE, bufsize=0)
        active.add(self.process)
        self.wire = bytearray()
        self.states = []
        self.sources = []
        deadline = time.monotonic()+2
        while b'\x1b[c' not in self.wire:
            assert time.monotonic() < deadline
            if select.select([self.master], [], [], .01)[0]: self.drain()
        self.send(f'\x1b[=1;{offer};96s\x1b[?63;4c'.encode())
        assert self.line() == f'OPEN {offer}\n'.encode()

    def drain(self):
        while select.select([self.master], [], [], 0)[0]: self.wire.extend(os.read(self.master, 65536))

    def send(self, data):
        assert os.write(self.master, data) == len(data)

    def line(self, drain=True):
        data = b''
        deadline = time.monotonic()+5
        while not data.endswith(b'\n'):
            assert time.monotonic() < deadline, self.name+': fixture deadline'
            ready = select.select([self.process.stdout, self.master] if drain else [self.process.stdout], [], [], .01)[0]
            if self.master in ready: self.drain()
            if self.process.stdout in ready:
                byte = os.read(self.process.stdout.fileno(), 1)
                assert byte, (self.name, data, self.process.poll(), self.process.stderr.read())
                data += byte
        if drain: self.drain()
        return data

    def call(self, command, drain=True):
        self.process.stdin.write((command+'\n').encode())
        state = json.loads(self.line(drain))
        assert state['count']+bool(state['inflight']) <= 2, state
        assert max(state['latest'], state['pending']) <= 4096*4096*3
        self.states.append(state)
        return state

    def submit(self, pixels, drain=True):
        path = artifacts/f'{self.name}-source-{len(self.sources)}.rgb'
        path.write_bytes(pixels)
        self.sources.append(bytes(pixels))
        return self.call('s '+str(path), drain)

    def poll(self, timeout=20): return self.call(f'p {timeout}')

    def ack(self, frame):
        self.send(f'\x1b[={frame}n'.encode())
        return self.poll()

    def close(self):
        self.process.stdin.write(b'q\n')
        assert self.line() == b'CLOSE 0\n'
        assert self.process.wait(timeout=2) == 0
        assert termios.tcgetattr(self.slave) == self.before
        assert fcntl.fcntl(self.slave, fcntl.F_GETFL) == self.flags
        (artifacts/(self.name+'.wire')).write_bytes(self.wire)
        (artifacts/(self.name+'.states.json')).write_text(json.dumps(self.states, indent=2)+'\n')

    def cleanup(self):
        if self.process.poll() is None: self.process.kill()
        self.process.communicate(timeout=2)
        active.discard(self.process)
        os.close(self.master); os.close(self.slave)


def replay(peer, expected, rejected=()):
    """Never update visible pixels until a complete numbered frame commits."""
    canvas = bytearray(peer.width*peer.height*3)
    reference = 0
    stage = None
    rects, copy = [], None
    frames = []
    total = 0
    geometry = False
    stream_started = False
    tokens = list(re.finditer(rb'\x1bP[^\x1b]*\x1b\\|\x1b\[=[0-9;]+[twvn]', peer.wire))
    assert len(re.findall(rb'\x1bP', peer.wire)) == sum(t[0].startswith(b'\x1bP') for t in tokens)
    for token in tokens:
        data = token[0]
        total += len(data)
        visible_before = bytes(canvas)
        if data == b'\x1b[=1w':
            assert peer.offer & 2
            stream_started = True; reference = 0
        elif data.endswith(b't'):
            assert not (peer.offer & 2) or stream_started
            assert data == f'\x1b[=1;{peer.width};{peer.height};1;1t'.encode()
            geometry = True; reference = 0
        elif data.startswith(b'\x1bP'):
            match = re.fullmatch(rb'\x1bP=1;(\d+);(\d+);(\d+);(\d+);(\d+)r([A-Za-z0-9+/]+)\x1b\\', data)
            assert match and geometry
            x,y,w,h,count = map(int, match.groups()[:5])
            assert w > 0 and h > 0 and x+w <= peer.width and y+h <= peer.height
            payload = match[6]
            compressed = base64.b64decode(payload+b'='*(-len(payload)%4), validate=True)
            assert len(compressed) == count
            assert base64.b64encode(compressed).rstrip(b'=') == payload
            decoder = zlib.decompressobj()
            pixels = decoder.decompress(compressed, w*h*3+1)
            assert decoder.eof and not decoder.unused_data and not decoder.unconsumed_tail
            assert len(pixels) == w*h*3
            if stage is None: stage = bytearray(canvas)
            for row in range(h):
                at = ((y+row)*peer.width+x)*3
                stage[at:at+w*3] = pixels[row*w*3:(row+1)*w*3]
            rects.append([x,y,w,h])
        elif data.endswith(b'v'):
            values = list(map(int, data[3:-1].split(b';')))
            version, ref, x,y,w,h,destination,rows,source = values
            assert version == 1 and ref == reference and reference != 0
            assert stage is None and not copy and not rects
            assert w > 0 and h > 0 and rows > 0 and destination != source
            assert x+w <= peer.width and y+h <= peer.height
            assert destination+rows <= h and source+rows <= h
            stage = bytearray(canvas)
            for row in range(rows):
                dst = ((y+destination+row)*peer.width+x)*3
                src = ((y+source+row)*peer.width+x)*3
                stage[dst:dst+w*3] = canvas[src:src+w*3]
            copy = values
        elif data.endswith(b'n'):
            frame = int(data[3:-1])
            full = not copy and rects == [[0,0,peer.width,peer.height]]
            assert stage is not None
            if peer.offer & 2 and not full:
                assert reference and frame == (1 if reference == 999999 else reference+1)
            if copy:
                _,ref,x,y,w,h,destination,rows,source = copy
                residuals = []
                if destination: residuals.append([x,y,w,destination])
                if destination+rows < h: residuals.append([x,y+destination+rows,w,h-destination-rows])
                assert rects == residuals, (rects, residuals)
            if frame in rejected:
                reference = 0
                assert canvas == visible_before
            else:
                assert stage == expected[len(frames)], (peer.name, frame)
                canvas = stage
                reference = frame
            frames.append(dict(id=frame, full=full, copy=copy, residuals=rects,
                               bytes=total, rejected=frame in rejected))
            stage, copy, rects, total = None, None, [], 0
            continue
        assert canvas == visible_before, 'partial frame became visible before its marker'
    assert len(frames) == len(expected) and stage is None
    assert stream_started == bool(peer.offer & 2)
    (artifacts/(peer.name+'.replay.json')).write_text(json.dumps(frames, indent=2)+'\n')
    return frames


def run(name, function, **options):
    peer = Peer(name, **options)
    try:
        details = function(peer)
        peer.close()
        results.append(dict(name=name, failures=0, **details))
        return details
    finally: peer.cleanup()


def directions(peer):
    w,h = peer.width,peer.height
    images = [pattern(w,h)]
    images.append(shift(images[-1],w,h,3,10))
    images.append(shift(images[-1],w,h,-2,20))
    middle = bytearray(images[-1])
    box = pattern(40,32,31)
    for row in range(32):
        if 3 <= row < 27:
            source = ((5+row-2)*w+8)*3
            box[row*40*3:(row+1)*40*3] = images[-1][source:source+40*3]
        at = ((5+row)*w+8)*3
        middle[at:at+40*3] = box[row*40*3:(row+1)*40*3]
    images.append(middle)
    tiny = bytearray(middle); tiny[(24*w+32)*3] ^= 0x7f
    images.append(tiny)
    for frame,pixels in enumerate(images,1):
        assert peer.submit(pixels)['written'] == frame
        assert peer.ack(frame)['reference'] == frame
    frames = replay(peer,images)
    if peer.offer & 2:
        for frame in frames[1:4]: assert frame['copy'] and frame['copy'][1] == frame['id']-1
        assert len(frames[3]['residuals']) == 2
        assert not frames[4]['copy']
    else: assert not any(f['copy'] for f in frames)
    return dict(frames=len(frames), serialized=[f['bytes'] for f in frames])


def unprofitable(peer):
    images = [bytes([1,2,3,4,5,6]), bytes([4,5,6,7,8,9])]
    for frame,pixels in enumerate(images,1): peer.submit(pixels); peer.ack(frame)
    frames = replay(peer,images)
    assert not frames[1]['copy']
    return dict(frames=2, serialized=[f['bytes'] for f in frames])


def rejection(peer):
    w,h = peer.width,peer.height
    first = pattern(w,h); second = shift(first,w,h,3,9)
    third = shift(second,w,h,-2,11)
    peer.submit(first); peer.ack(1)
    peer.submit(second)
    peer.send(b'\x1b[=2x')
    state = peer.poll(50)
    assert state['generation'] == 1 and state['written'] == 3 and not state['reference'], state
    peer.send(b'\x1b[=2n\x1b[=2x\x1b[=999999n')
    assert not peer.poll()['history']
    assert peer.ack(3)['reference'] == 3
    peer.submit(third); peer.ack(4)
    # A repair completed by a later poll deliberately has no damage history.
    # A fresh complete submission then supplies an acknowledged copy base.
    fourth = shift(third,w,h,3,33)
    peer.submit(fourth); peer.ack(5)
    frames = replay(peer,[first,first,second,third,fourth],rejected=(2,))
    assert frames[1]['copy'] and frames[2]['full'] and frames[4]['copy'][1] == 4
    return dict(frames=5, repair=3, generation=1)


def delayed(peer):
    w,h = peer.width,peer.height
    images = [pattern(w,h)]
    for delta in (3,-2,3): images.append(shift(images[-1],w,h,delta,20+delta))
    peer.submit(images[0]); peer.submit(images[1])
    assert not peer.ack(1)['history']
    peer.submit(images[2])
    assert peer.ack(3)['reference'] == 3
    peer.submit(images[3]); peer.ack(4)
    frames = replay(peer,images)
    assert all(f['full'] for f in frames[:3]) and frames[3]['copy'][1] == 3
    return dict(frames=4, delayedAck=1)


def inflight_rejection(peer):
    w,h = peer.width,peer.height
    first = pattern(w,h); second = shift(first,w,h,3,9)
    latest = pattern(w,h,71); after = shift(latest,w,h,-3,19)
    peer.submit(first); peer.ack(1)
    peer.submit(second)
    state = peer.submit(latest,drain=False)
    assert state['inflight'] == 3 and state['result'] == 3
    peer.send(b'\x1b[=2x')
    deadline = time.monotonic()+3
    while True:
        state = peer.poll(20)
        if state['written'] == 3: break
        assert time.monotonic() < deadline, state
    assert state['generation'] == 1 and state['inflight'] == 4 and not state['reference'], state
    peer.send(b'\x1b[=3n\x1b[=2x')
    assert not peer.poll(0)['history'], 'old-generation ACK restored reference'
    while True:
        state = peer.poll(100)
        if state['written'] == 4 and not state['inflight']: break
        assert time.monotonic() < deadline, state
    peer.send(b'\x1b[=3n\x1b[=3x')
    assert not peer.poll()['history']
    assert peer.ack(4)['reference'] == 4
    peer.submit(latest); peer.ack(5)
    peer.submit(after); peer.ack(6)
    frames = replay(peer,[first,first,latest,latest,latest,after],rejected=(2,))
    assert frames[1]['copy'] and frames[2]['full'] and frames[3]['full']
    assert frames[4]['full'] and frames[5]['copy'][1] == 5
    return dict(frames=6, repair=4, generation=1, oldGenerationAck=3)


try:
    baseline = run('ordinary-rgb',directions,offer=5)
    copies = run('overlap-up-down-interior',directions)
    assert all(copies['serialized'][i] < baseline['serialized'][i] for i in (1,2,3))
    ordinary_tiny = run('ordinary-tiny',unprofitable,offer=5,width=1,height=2)
    copy_tiny = run('unprofitable-copy',unprofitable,width=1,height=2)
    assert ordinary_tiny['serialized'][1] == copy_tiny['serialized'][1]
    run('nak-poll-only-repair',rejection)
    run('delayed-ack',delayed)
    run('nak-old-packet-inflight',inflight_rejection,width=256,height=256)
finally: assert not active, 'unsettled fixture processes'
(artifacts/'summary.json').write_text(json.dumps(results,indent=2)+'\n')
print(f'plus_scroll: {len(results)} PTY cases, {sum(x["frames"] for x in results)} staged frames, 0 failures; 0 held operations')
