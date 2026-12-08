# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Dyne.org foundation
# Designed, written and maintained by Denis Roio <jaromil@dyne.org>
"""Capture real PTY output, replay with a small independent SIXEL receiver,
and compare a separately linked palette-aware libsixel decoder oracle."""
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
sys.dont_write_bytecode = True
from plain_decode import decode

presenter, oracle, artifact_dir, damage_presenter = sys.argv[1:]
artifacts = Path(artifact_dir)
artifacts.mkdir(exist_ok=True)
colors = [(255,0,0),(0,255,0),(0,0,255),(255,255,0),
          (255,0,255),(0,255,255),(255,255,255),(0,0,0)]


results = []
def case(name, source, canvas, mode=2, fallback=False, unsupported=False, query_only=False, stalled=False):
    master, slave = os.openpty()
    process = None
    before = termios.tcgetattr(slave)
    flags = fcntl.fcntl(slave, fcntl.F_GETFL)
    width, height = canvas
    try:
        geometry = (1, 2, 0, 0) if fallback else (1, 1, width, height)
        fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack('HHHH', *geometry))
        command = [presenter, str(slave), *map(str, source),
                   '5' if query_only else '2' if unsupported else '0']
        if query_only:
            command.append('query-only')
        elif stalled:
            command.append('stalled')
        process = subprocess.Popen(command, pass_fds=(slave,),
                                   stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        wire = b''
        replied = mode_replied = False
        deadline = time.monotonic() + 4
        while process.poll() is None or select.select([master], [], [], 0)[0]:
            assert time.monotonic() < deadline, name + ': process deadline'
            if not select.select([master], [], [], .01)[0]:
                continue
            wire += os.read(master, 65536)
            if not replied and b'\x1b[c' in wire:
                os.write(master, b'\x1b[?63;4c')
                replied = True
            if not mode_replied and b'\x1b[?80$p' in wire:
                if mode is not None:
                    os.write(master, f'\x1b[?80;{mode}$y'.encode())
                mode_replied = True
                if stalled:
                    # Hold the receiver until the real writer deadline fires.
                    # Every held operation is then drained and settled below.
                    assert select.select([process.stdout], [], [], 2)[0], name
                    assert process.stdout.readline() == b'first packet timed out\n', name
        stdout, stderr = process.communicate(timeout=1)
        assert process.returncode == 0, (name, process.returncode, stdout, stderr)
        assert termios.tcgetattr(slave) == before
        assert fcntl.fcntl(slave, fcntl.F_GETFL) == flags
        (artifacts / (name + '.wire')).write_bytes(wire)
        assert b'\x1b[=' not in wire.replace(b'\x1b[=1s', b''), name
        assert b'\x1bP=' not in wire, name
        packets = re.findall(rb'\x1bP[^\x1b]*\x1b\\', wire)
        assert len(packets) == (0 if unsupported or query_only else 2), (name, len(packets))
        if query_only:
            assert b'\x1b[?80h' not in wire and b'\x1b[?80l' not in wire, (name, wire)
        elif not unsupported:
            assert wire.count(b'\x1b[?80h\x1b[H\x1bP') == 2, name
            assert wire.endswith(b'\x1b[?80h' if mode in (1,3) else b'\x1b[?80l'), name
        for index, packet in enumerate(packets):
            path = artifacts / f'{name}-{index}.sixel'
            path.write_bytes(packet)
            decoded_width, decoded_height, pixels = decode(packet)
            assert (decoded_width, decoded_height) == canvas, (name, decoded_width, decoded_height)
            independent = subprocess.run([oracle, path], capture_output=True, check=True).stdout
            dimensions, oracle_pixels = independent.split(b'\n', 1)
            assert dimensions == f'{width} {height}'.encode(), (name, dimensions)
            assert len(oracle_pixels) == len(pixels)
            assert max(abs(a-b) for a,b in zip(pixels, oracle_pixels)) <= 1, name
            expected = bytes(channel for y in range(height) for x in range(width)
                             for channel in (colors[(x+3*y+index)%8]
                                 if x < source[0] and y < source[1] else (0,0,0)))
            assert max(abs(a-b) for a,b in zip(pixels, expected)) <= 8, name
        results.append(dict(name=name, frames=len(packets), bytes=len(wire), failures=0))
    finally:
        if process and process.poll() is None:
            process.kill()
            process.communicate()
        os.close(slave)
        os.close(master)


case('odd-padded-bars', (13,11), (13,11))
case('clip', (19,17), (7,9), mode=1)
case('black-fill', (5,3), (13,11))
for tiny_height in range(1,6):
    case(f'tiny-{tiny_height}', (1,tiny_height), (1,tiny_height))
case('fallback', (7,5), (16,16), fallback=True, mode=None)
case('oversized', (1,1), (4097,1), unsupported=True)
case('query-only-pressure', (3,3), (3,3), query_only=True)
case('stalled-packet-reuse', (128,128), (128,128), stalled=True)
(artifacts / 'summary.json').write_text(json.dumps(results, indent=2)+'\n')
print(f'plain_frames: {len(results)} cases, {sum(x["frames"] for x in results)} frames, 0 failures')
subprocess.run([sys.executable, str(Path(__file__).with_name('plain_damage.py')),
                damage_presenter, oracle, artifact_dir], check=True)
