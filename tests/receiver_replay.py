# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Dyne.org foundation
# Designed, written and maintained by Denis Roio <jaromil@dyne.org>
"""Replay production captures through sixel-desktop's independently built VT."""
import datetime
import fcntl
import hashlib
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

if sys.argv[1:] == ['--unavailable']:
    print('receiver_replay unavailable: configure SIXEL_SCREEN_RECEIVER_SOURCE to a sixel-desktop checkout')
    sys.exit(77)
producer, receiver, evidence = sys.argv[1:]
root = Path(evidence)
root.mkdir(exist_ok=True)
cases = []


def expected(step):
    pixels = bytearray()
    for y in range(90):
        for x in range(96):
            yy = (y + 10) % 90 if step == 2 else y
            color = (x * 13 + yy * 7 + (x * yy) % 19) % 8
            if step == 1 and (x, y) == (25, 21):
                color ^= 1
            pixels.extend(255 if color & bit else 0 for bit in (1, 2, 4))
    return pixels


margin_origin = b'\x1b[2;8r\x1b[?6h'
for name, origin_status, prelude in (
        ('plain', 2, b''), ('plus', None, b''),
        ('origin-set', 1, margin_origin), ('origin-unreported', None, margin_origin)):
    plus = name == 'plus'
    master, slave = os.openpty()
    fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack('HHHH', 9, 16, 96, 90))
    attributes = termios.tcgetattr(slave)
    process = subprocess.Popen([producer, str(slave)], pass_fds=(slave,),
        stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    wire = bytearray()
    acknowledgments = set()
    mode_replies = set()
    try:
        def drain():
            while select.select([master], [], [], 0)[0]:
                wire.extend(os.read(master, 65536))
            for match in re.finditer(rb'\x1b\[=(\d+)n', wire):
                if match.start() not in acknowledgments:
                    os.write(master, b'\x1b[=' + match[1] + b'n')
                    acknowledgments.add(match.start())
            for mode, status in ((6, origin_status), (80, 2)):
                if status is not None and mode not in mode_replies and f'\x1b[?{mode}$p'.encode() in wire:
                    os.write(master, f'\x1b[?{mode};{status}$y'.encode())
                    mode_replies.add(mode)

        def line():
            data = b''
            end = time.monotonic() + 4
            while not data.endswith(b'\n'):
                assert time.monotonic() < end, name
                ready = select.select([master, process.stdout], [], [], .01)[0]
                if master in ready: drain()
                if process.stdout in ready:
                    byte = os.read(process.stdout.fileno(), 1)
                    assert byte, process.stderr.read()
                    data += byte
            drain()
            return data

        end = time.monotonic() + 2
        while b'\x1b[c' not in wire:
            assert time.monotonic() < end
            select.select([master], [], [], .01)
            drain()
        os.write(master, (b'\x1b[=1;31;96s' if plus else b'') + b'\x1b[?63;4c')
        assert line() == f'open {23 if plus else 0}\n'.encode()
        previous = len(wire)
        for step in (0, 1, 2):
            process.stdin.write(f'{step}\n'.encode()); process.stdin.flush()
            assert line() == b'ready\n'
            captured = bytes(wire)
            count = len(captured) - previous
            previous = len(captured)
            # Consume actual ACK before another frame so scroll has a reference.
            process.stdin.write(b'9\n'); process.stdin.flush()
            assert line() == b'ready\n'
            source = root / f'{name}-{step}.wire'
            source.write_bytes(prelude + captured)
            for chunk in (1, 7, 4096):
                target = root / f'{name}-{step}-{chunk}.rgb'
                command = [receiver, str(source), str(target), str(int(plus)), str(chunk)]
                start = datetime.datetime.now(datetime.timezone.utc).isoformat()
                result = subprocess.run(command, capture_output=True)
                assert result.returncode == 0, result.stderr
                pixels = target.read_bytes(); wanted = expected(step)
                assert len(pixels) == len(wanted)
                difference = max(abs(a-b) for a,b in zip(pixels,wanted))
                assert difference <= (0 if plus else 8), (name, step, chunk, difference)
                cases.append(dict(name=f'{name}-{step}-{chunk}', command=command,
                    cwd=os.getcwd(), exit=0, startedAt=start,
                    observedAt=datetime.datetime.now(datetime.timezone.utc).isoformat(),
                    maxChannelError=difference, wireBytes=count,
                    wireSha256=hashlib.sha256(prelude + captured).hexdigest(),
                    pixelSha256=hashlib.sha256(pixels).hexdigest()))
            if plus and step == 2:
                assert re.search(rb'\x1b\[=1;[0-9;]+v', captured), 'scroll not exercised'
            if step == 0: baseline = count
            if step == 1:
                if prelude:
                    assert captured.count(b'\x1b[?80h\x1b[H\x1bP') == 2, name
                else:
                    if not plus:
                        assert re.search(rb'\x1b\[\?80l\x1b\[\d+;\d+H\x1bP', captured), name
                    assert count < baseline, (name, count, baseline)
        process.stdin.write(b'-1\n'); process.stdin.flush()
        assert process.wait(timeout=2) == 0, process.stderr.read()
        drain()
        assert not re.search(rb'\x1b\[\?6[hl]', wire), name
        assert termios.tcgetattr(slave) == attributes
    finally:
        if process.poll() is None: process.kill()
        process.communicate(timeout=2)
        os.close(slave); os.close(master)

(root / 'summary.json').write_text(json.dumps(dict(cases=cases, executed=len(cases),
    failed=0, skipped=0, heldOperations=0), indent=2) + '\n')
print(f'receiver_replay: {len(cases)} independent VT comparisons, 0 failed, 0 skipped')
