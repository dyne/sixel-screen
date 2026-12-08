# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Dyne.org foundation
# Designed, written and maintained by Denis Roio <jaromil@dyne.org>
"""Independent real-PTY startup peer; assertions include exact wire bytes."""
import fcntl
import os
import select
import struct
import subprocess
import sys
import termios
import time

production, matrix = sys.argv[1:]
count = 0


def case(name, executable=production, reply=b'\x1b[?63;4c', expected=0,
         features=0, geometry=(24, 80, 640, 384), fragmented=False,
         suffix=b'', expected_canvas=None, controlling_alias=False):
    global count
    master, slave = os.openpty()
    process = None
    try:
        fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack('HHHH', *geometry))
        before = termios.tcgetattr(slave)
        flags = fcntl.fcntl(slave, fcntl.F_GETFL)
        started = time.monotonic()
        def acquire_terminal():
            os.setsid()
            fcntl.ioctl(slave, termios.TIOCSCTTY, 0)
        process = subprocess.Popen([executable, str(slave), '-2' if controlling_alias else str(slave), '150'],
                                   pass_fds=(slave,), stdout=subprocess.PIPE,
                                   stderr=subprocess.PIPE,
                                   preexec_fn=acquire_terminal if controlling_alias else None)
        query = b'\x1b[=1s'
        if not geometry[2] or not geometry[3]:
            query += b'\x1b[14t\x1b[16t'
        query += b'\x1b[c'
        wire = b''
        deadline = started + 2
        while len(wire) < len(query):
            assert time.monotonic() < deadline, name + ': query deadline'
            if select.select([master], [], [], .1)[0]:
                wire += os.read(master, 4096)
        assert wire == query, (name, wire, query)
        if fragmented:
            for byte in reply:
                os.write(master, bytes([byte]))
                time.sleep(.001)
        elif reply:
            os.write(master, reply)
        output, error = process.communicate(timeout=2)
        elapsed = time.monotonic() - started
        assert process.returncode == 0, (name, output, error)
        while select.select([master], [], [], 0)[0]:
            wire += os.read(master, 4096)
        assert wire == query + suffix, (name, wire, query + suffix)
        values = list(map(int, output.split()))
        assert values[0] == expected, (name, values)
        if expected == 0:
            canvas = expected_canvas or (geometry[2], geometry[3])
            assert values[1:] == [features, *canvas, geometry[1], geometry[0], 0], (name, values)
        assert termios.tcgetattr(slave) == before, name + ': termios restoration'
        assert fcntl.fcntl(slave, fcntl.F_GETFL) == flags, name + ': descriptor flags'
        if expected == 3:
            assert .12 <= elapsed < .7, (name, elapsed)
        else:
            assert elapsed < .7, (name, elapsed)
        count += 1
    finally:
        if process and process.poll() is None:
            process.kill()
            process.communicate()
        os.close(slave)
        os.close(master)


case('plain')
case('controlling-tty-alias', controlling_alias=True)
for executable in (production, matrix):
    for offer in range(32):
        for width in (640, 4096, 4097):
            selected = offer & 23
            if width > 4096:
                selected &= ~3
            if selected & 5 != 5:
                selected &= ~2
            case(f'mask-{executable}-{offer}-{width}', executable,
                 reply=f'\x1b[=1;{offer};96s\x1b[?63;4c'.encode(),
                 features=selected, geometry=(24, 80, width, 384),
                 suffix=f'\x1b[=1;{selected}s'.encode())
case('unknown-bits', matrix, reply=b'\x1b[=1;32799;96s\x1b[?63;4c',
     features=23, suffix=b'\x1b[=1;23s')
case('oversized-height', matrix, reply=b'\x1b[=1;31;96s\x1b[?63;4c',
     geometry=(24, 80, 640, 4097), features=20, suffix=b'\x1b[=1;20s')
case('fragmented', reply=b'\x1b[=1;31;96s\x1b[?63;4c', fragmented=True,
     features=23, suffix=b'\x1b[=1;23s')
for invalid in (b'\x1b[=2;31;96s', b'\x1b[=1;31;47s', b'\x1b[=1;31;769s',
                b'\x1b[=1;999999;96s', b'\x1b[=1;3x;96s', b'\x1b[=1;;96s'):
    case('invalid-offer-' + repr(invalid), reply=invalid + b'\x1b[?63;4c')
case('unsupported', reply=b'\x1b[?63;1;2c', expected=2)
case('rgb-still-requires-sixel', reply=b'\x1b[=1;31;96s\x1b[?63;1c', expected=2)
case('silent', reply=b'', expected=3)
case('malformed-da', reply=b'\x1b[?63;;4c', expected=3)
case('overflow-parser', reply=b'\x1b[' + b'0' * 256 + b'c\x1b[?63;4c')
case('da-option-not-class', reply=b'\x1b[?4c', expected=2)
case('pixel-query', geometry=(24, 80, 0, 0),
     reply=b'\x1b[4;480;800t\x1b[?63;4c', expected_canvas=(800, 480))
case('cell-query', geometry=(24, 80, 0, 0),
     reply=b'\x1b[6;20;10t\x1b[?63;4c', expected_canvas=(800, 480))
case('fallback-geometry', geometry=(24, 80, 0, 0), expected_canvas=(640, 384))
case('no-grid', geometry=(0, 0, 0, 0), expected=2)

# Redirected output is rejected before any query, even with a real tty input.
master, slave = os.openpty()
read_fd, write_fd = os.pipe()
try:
    completed = subprocess.run([production, str(slave), str(write_fd), '150'],
                               pass_fds=(slave, write_fd), capture_output=True,
                               timeout=2)
    os.close(write_fd)
    assert completed.returncode == 0
    assert completed.stdout.split()[0] == b'2', completed.stdout
    assert os.read(read_fd, 1024) == b''
    assert not select.select([master], [], [], 0)[0]
    count += 1
finally:
    os.close(read_fd)
    os.close(slave)
    os.close(master)

# Different terminals and descriptors with the wrong access direction must
# fail validation without touching either peer.
master, slave = os.openpty()
other_master, other_slave = os.openpty()
readonly = os.open(os.ttyname(slave), os.O_RDONLY | os.O_NOCTTY)
try:
    before = termios.tcgetattr(slave)
    for output_fd in (other_slave, readonly):
        completed = subprocess.run([production, str(slave), str(output_fd), '150'],
                                   pass_fds=(slave, output_fd), capture_output=True,
                                   timeout=2)
        assert completed.returncode == 0
        assert completed.stdout.split()[0] == b'1', completed.stdout
        assert not select.select([master, other_master], [], [], 0)[0]
        assert termios.tcgetattr(slave) == before
        count += 1
finally:
    for fd in (readonly, slave, master, other_slave, other_master):
        os.close(fd)
print(f'negotiation: {count} executed, {count} passed, 0 failed, 0 skipped')
