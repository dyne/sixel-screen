# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Dyne.org foundation
# Designed, written and maintained by Denis Roio <jaromil@dyne.org>
"""Independent RGB24 wire receiver: strict Base64, bounded zlib, exact pixels."""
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


def expected(sw, sh, width, height, step, stalled):
    pixels = bytearray(width * height * 3)
    for y in range(min(sh, height)):
        for x in range(min(sw, width)):
            if stalled:
                v = y * sw + x + 1
                v = (v ^ (v << 13)) & 0xffffffff
                v ^= v >> 17
                v = (v ^ (v << 5)) & 0xffffffff
                color = (v & 255, (v >> 8) & 255, (v >> 16) & 255)
            else:
                color = ((17+53*x+19*y) & 255, (33+7*x+67*y) & 255,
                         (251-23*x-41*y) & 255)
            if step and x == sw//2 and y == sh//2:
                color = (123, 45, 67)
            pixels[(y*width+x)*3:(y*width+x+1)*3] = bytes(color)
    return pixels


def case(name, source, canvas, stalled=False, resize=False):
    master, slave = os.openpty()
    process = None
    wire = bytearray()
    width, height = canvas
    try:
        geometry = struct.pack('HHHH', 1, 1, width, height)
        fcntl.ioctl(slave, termios.TIOCSWINSZ, geometry)
        before = termios.tcgetattr(slave)
        flags = fcntl.fcntl(slave, fcntl.F_GETFL)
        process = subprocess.Popen([presenter, str(slave), *map(str, source), str(int(stalled))],
                                   pass_fds=(slave,), stdin=subprocess.PIPE,
                                   stdout=subprocess.PIPE, stderr=subprocess.PIPE, bufsize=0)
        def drain():
            while select.select([master], [], [], 0)[0]:
                wire.extend(os.read(master, 65536))
        def line(drain_wire=True):
            data = b''
            deadline = time.monotonic() + 5
            while not data.endswith(b'\n'):
                assert time.monotonic() < deadline, name + ': fixture deadline'
                ready = select.select([process.stdout, master] if drain_wire else [process.stdout], [], [], .01)[0]
                if drain_wire and master in ready:
                    wire.extend(os.read(master, 65536))
                if process.stdout in ready:
                    byte = os.read(process.stdout.fileno(), 1)
                    assert byte, (name, data, process.poll(), process.stderr.read())
                    data += byte
            if drain_wire:
                drain()
            return data
        deadline = time.monotonic() + 2
        while b'\x1b[c' not in wire:
            assert time.monotonic() < deadline
            if select.select([master], [], [], .01)[0]:
                wire.extend(os.read(master, 4096))
        assert wire == b'\x1b[=1s\x1b[c', wire
        os.write(master, b'\x1b[=1;1;96s\x1b[?63;4c')
        assert line() == b'OPEN\n'
        ends = []
        for step in range(3):
            if resize and step == 1:
                fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack('HHHH', 2, 2, 10, 10))
            process.stdin.write(b'x')
            assert line(not (stalled and step == 0)) == f'STEP {step} {3 if stalled and step == 0 else 0}\n'.encode()
            if stalled and step == 0:
                drain()
            ends.append(len(wire))
        assert line() == b'CLOSE\n'
        assert process.wait(timeout=2) == 0
        drain()
        assert termios.tcgetattr(slave) == before
        assert fcntl.fcntl(slave, fcntl.F_GETFL) == flags
        (artifacts / (name + '.wire')).write_bytes(wire)
        stream = bytes(wire)
        assert stream.startswith(b'\x1b[=1s\x1b[c\x1b[=1;1s')
        stream = stream[len(b'\x1b[=1s\x1b[c\x1b[=1;1s'):]
        geometry = f'\x1b[=1;{width};{height};1;1t'.encode()
        canvas_pixels = bytearray(width * height * 3)
        rectangles = []
        compressed_lengths = []
        frame = 0
        while stream:
            new_canvas = stream.startswith(geometry)
            if new_canvas:
                stream = stream[len(geometry):]
            match = re.match(rb'\x1bP=1;(\d+);(\d+);(\d+);(\d+);(\d+)r([A-Za-z0-9+/]+)\x1b\\', stream)
            assert match, (name, stream[:100])
            x, y, w, h, count = map(int, match.groups()[:5])
            payload = match[6]
            assert w > 0 and h > 0 and x+w <= width and y+h <= height
            assert 0 < count <= w*h*3 + w*h*3//4 + 128
            assert len(payload) == (4*count+2)//3
            compressed = base64.b64decode(payload + b'=' * (-len(payload) % 4), validate=True)
            assert len(compressed) == count
            assert base64.b64encode(compressed).rstrip(b'=') == payload
            decoder = zlib.decompressobj()
            pixels = decoder.decompress(compressed, w*h*3+1)
            assert decoder.eof and not decoder.unused_data and not decoder.unconsumed_tail
            assert len(pixels) == w*h*3
            if frame == 0 or new_canvas:
                assert new_canvas and (x, y, w, h) == (0, 0, width, height)
            for row in range(h):
                at = ((y+row)*width+x)*3
                canvas_pixels[at:at+w*3] = pixels[row*w*3:(row+1)*w*3]
            assert canvas_pixels == expected(*source, width, height, frame, stalled), name
            rectangles.append((x, y, w, h))
            compressed_lengths.append(count)
            stream = stream[match.end():]
            frame += 1
        assert len(rectangles) == 2, (name, rectangles)
        if not stalled:
            assert rectangles[1] == (source[0]//2, source[1]//2, 1, 1), rectangles
            assert ends[1] == ends[2], 'unchanged frame emitted bytes'
        else:
            assert rectangles[1] == (0, 0, width, height), 'timeout became a reference'
        results.append(dict(name=name, frames=frame, rectangles=rectangles,
                            compressedBytes=compressed_lengths, bytes=len(wire), failures=0))
    finally:
        if process and process.poll() is None:
            process.kill()
            process.communicate(timeout=2)
        os.close(slave)
        os.close(master)


case('padded-3-by-2-chart', (3, 2), (3, 2))
case('interior', (19, 17), (19, 17))
case('fixed-startup-canvas', (19, 17), (19, 17), resize=True)
case('clip', (9, 7), (5, 5))
case('black-fill', (3, 2), (11, 9))
case('maximum-width', (3, 2), (4096, 2))
case('maximum-height', (3, 2), (3, 4096))
case('maximum-canvas', (3, 2), (4096, 4096))
case('stalled-owned-packet', (256, 256), (256, 256), stalled=True)
(artifacts / 'summary.json').write_text(json.dumps(results, indent=2)+'\n')
print(f'plus_frames: {len(results)} cases, {sum(x["frames"] for x in results)} frames, 0 failures; 0 held operations')
