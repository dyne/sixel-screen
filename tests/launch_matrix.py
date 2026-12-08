# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Dyne.org foundation
# Designed, written and maintained by Denis Roio <jaromil@dyne.org>
"""Build the real example outside the source tree; drive both installed ABIs."""
import argparse
import base64
import datetime
import fcntl
import hashlib
import json
import os
from pathlib import Path
import re
import select
import shlex
import shutil
import struct
import subprocess
import sys
import tempfile
import termios
import time
import zlib
sys.dont_write_bytecode = True
from plain_decode import decode

parser = argparse.ArgumentParser()
for name in ('build', 'source', 'cmake', 'compiler', 'launcher', 'pkg-config',
             'readelf', 'libdir', 'dependency-pcdir', 'dependency-libdir'):
    parser.add_argument('--' + name, required=True)
parser.add_argument('--prebuilt-root', type=Path)
parser.add_argument('--guide', type=Path)
args = parser.parse_args()
root = Path(tempfile.mkdtemp(prefix='launch-matrix-', dir=args.build))
prefix = root / 'prefix'
env = dict(os.environ)
env.pop('PKG_CONFIG_PATH', None)
env['PKG_CONFIG_LIBDIR'] = os.pathsep.join((str(prefix / args.libdir / 'pkgconfig'),
                                         args.dependency_pcdir))
env['LD_LIBRARY_PATH'] = args.dependency_libdir
records, cases = [], []
documented = {}
if args.prebuilt_root:
    assert args.guide, 'prebuilt consumers require the tested guide'
    for block in ('run', 'checksum'):
        match = re.search(r'<!-- docs:' + block + r' -->\n```bash\n(.*?)\n```',
                          args.guide.read_text(), re.S)
        assert match, block
        commands = [shlex.split(line) for line in match[1].splitlines()]
        assert len(commands) == 2
        for variant, command in zip(('shared', 'static'), commands):
            assert command == [f'./framebuffer-{variant}',
                               'terminal' if block == 'run' else 'checksum',
                               '--report', f'{variant}{"" if block == "run" else "-checksum"}.report']
            documented[variant, block] = command


def run(command, cwd=root):
    start = datetime.datetime.now(datetime.timezone.utc).isoformat()
    result = subprocess.run(list(map(str, command)), cwd=cwd, env=env,
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    log = root / f'command-{len(records):02d}.log'
    log.write_bytes(result.stdout)
    records.append(dict(command=list(map(str, command)), cwd=str(cwd),
                        exit=result.returncode, startedAt=start,
                        observedAt=datetime.datetime.now(datetime.timezone.utc).isoformat(),
                        log=str(log), sha256=hashlib.sha256(result.stdout).hexdigest()))
    (root / 'commands.json').write_text(json.dumps(records, indent=2) + '\n')
    assert result.returncode == 0, (command, result.stdout.decode(errors='replace'))
    return result.stdout.decode().strip()


def scene(width, height):
    pixels = bytearray(width * height * 3)
    for y in range(min(height, 24)):
        for x in range(min(width, 32)):
            color = (x // 8 + y // 6) % 8
            pixels[(y*width+x)*3:(y*width+x+1)*3] = bytes(
                255 if color & bit else 0 for bit in (1, 2, 4))
    return pixels


value = 14695981039346656037
for byte in scene(32, 24):
    value = ((value ^ byte) * 1099511628211) & ((1 << 64) - 1)
checksum_line = f'checksum {value:016x}\n'


def replay(wire, plus):
    if plus:
        packets = list(re.finditer(rb'\x1bP=1;(\d+);(\d+);(\d+);(\d+);(\d+)r([A-Za-z0-9+/]+)\x1b\\', wire))
        assert packets
        geometry = list(re.finditer(rb'\x1b\[=1;(\d+);(\d+);(\d+);(\d+)t', wire))
        for packet in packets:
            preceding = [g for g in geometry if g.end() <= packet.start()]
            assert preceding
            width, height, _, _ = map(int, preceding[-1].groups())
            x, y, w, h, count = map(int, packet.groups()[:5])
            assert (x, y, w, h) == (0, 0, width, height)
            encoded = packet[6]
            compressed = base64.b64decode(encoded + b'=' * (-len(encoded) % 4), validate=True)
            assert len(compressed) == count
            assert zlib.decompress(compressed) == scene(width, height)
        assert b'\x1b[=1;23s' in wire
    else:
        packets = re.findall(rb'\x1bP[0-9;]*q.*?\x1b\\', wire, re.S)
        assert packets and b'\x1bP=1;' not in wire and b'\x1b[=1;23s' not in wire
        for packet in packets:
            width, height, pixels = decode(packet)
            expected = scene(width, height)
            assert len(pixels) == len(expected)
            # Ordinary SIXEL passes through libsixel's adaptive quantizer and
            # percentage palette; the established plain oracle allows 8 levels.
            assert max(abs(a-b) for a, b in zip(pixels, expected)) <= 8
    return len(packets)


def attached(executable, variant, mode):
    master, slave = os.openpty()
    fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack('HHHH', 4, 4, 32, 24))
    before = termios.tcgetattr(slave)
    flags = fcntl.fcntl(slave, fcntl.F_GETFL)
    name = variant + '-' + mode
    cwd = args.prebuilt_root or root
    report = root / (name + '.report')
    start = datetime.datetime.now(datetime.timezone.utc).isoformat()
    command = [str(executable), 'checksum' if mode == 'checksum' else 'terminal', '--report', str(report)]
    if args.prebuilt_root:
        command = documented[variant, 'checksum' if mode == 'checksum' else 'run']
        report = cwd / command[-1]
    process = subprocess.Popen(command, cwd=cwd, env=env, stdin=slave, stdout=slave,
                               stderr=subprocess.PIPE)
    wire = bytearray()
    replied = sent = resized = quit_sent = False
    acknowledged = set()
    try:
        deadline = time.monotonic() + 6
        while process.poll() is None:
            assert time.monotonic() < deadline, (name, bytes(wire), report.read_text() if report.exists() else '')
            if select.select([master], [], [], .01)[0]:
                wire.extend(os.read(master, 65536))
            data = bytes(wire)
            if b'\x1b[c' in data and not replied and mode != 'silent':
                reply = (b'\x1b[?63;1c' if mode == 'unsupported' else
                         (b'\x1b[=1;31;96s' if mode == 'plus' else b'') + b'\x1b[?63;4c')
                os.write(master, reply)
                replied = True
            # Reply to mode queries; mouse stays in cell coordinates.
            for match in re.finditer(rb'\x1b\[\?(80|1000|1002|1003|1006|1016)\$p', data):
                token = ('mode', match.start())
                if token not in acknowledged:
                    os.write(master, b'\x1b[?' + match[1] + b';2$y')
                    acknowledged.add(token)
            for match in re.finditer(rb'\x1b\[=(\d+)n', data):
                token = ('frame', match.start())
                if token not in acknowledged:
                    os.write(master, b'\x1b[=' + match[1] + b'n')
                    acknowledged.add(token)
            text = report.read_text() if report.exists() else ''
            if mode in ('plain', 'plus'):
                if not sent and 'open ' in text and b'\x1b[?1006h' in data:
                    os.write(master, b'A\xc3\xa9\x1b[A\x1b[<0;2;3M')
                    sent = True
                if 'mouse 0 0 0 1 2 1 0\n' in text and not resized:
                    fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack('HHHH', 5, 5, 40, 30))
                    resized = True
                # Wait until a complete second image exists before quitting.
                frame_count = len(re.findall(rb'\x1bP(?:=1;|[0-9;]*q)', data))
                if resized and 'resize 5 5 40 30 ' in text and frame_count >= 2 and not quit_sent:
                    os.write(master, b'q')
                    quit_sent = True
        while select.select([master], [], [], 0)[0]:
            wire.extend(os.read(master, 65536))
        assert process.wait(timeout=1) == 0, process.stderr.read()
        assert process.stderr.read() == b''
        assert termios.tcgetattr(slave) == before
        assert fcntl.fcntl(slave, fcntl.F_GETFL) == flags
        text = report.read_text()
        saved_report = root / (name + '.report')
        saved_report.write_text(text)
        (root / (name + '.wire')).write_bytes(wire)
        frames = 0
        if mode in ('plain', 'plus'):
            assert f'open {23 if mode == "plus" else 0} 32 24\n' in text
            for event in ('text 0 41\n', 'text 0 c3a9\n', 'key 0 4\n',
                          'mouse 0 0 0 1 2 1 0\n', 'text 0 71\n', 'close 0\n'):
                assert text.count(event) == 1, (name, event, text)
            assert text.index('text 0 41') < text.index('text 0 c3a9') < text.index('key 0 4') < text.index('mouse ')
            frames = replay(bytes(wire), mode == 'plus')
            # With real ACK replies the committed resize event can cause the
            # example to resubmit before the new canvas is acknowledged.
            assert 2 <= frames <= (3 if mode == 'plus' else 2), (name, frames)
            assert b'open ' not in wire and b'text ' not in wire and b'checksum ' not in wire
        elif mode == 'checksum':
            assert not wire, bytes(wire)
            assert text == checksum_line
        else:
            assert checksum_line in text and f'fallback {2 if mode == "unsupported" else 3}\n' in text
            assert bytes(wire) == b'\x1b[=1s\x1b[c', wire
        cases.append(dict(name=name, command=command, cwd=str(cwd), exit=0,
                          startedAt=start, observedAt=datetime.datetime.now(datetime.timezone.utc).isoformat(),
                          bytes=len(wire), frames=frames, report=str(saved_report), failures=0))
    finally:
        if process.poll() is None:
            process.kill()
        process.communicate(timeout=2)
        os.close(slave)
        os.close(master)


if not args.prebuilt_root:
    run([args.cmake, '--install', args.build, '--prefix', prefix])
    cflags = shlex.split(run([args.pkg_config, '--cflags', 'sixel-screen']))
    libdir = Path(run([args.pkg_config, '--variable=libdir', 'sixel-screen']))
for variant in ('shared', 'static'):
    if args.prebuilt_root:
        executable = args.prebuilt_root / ('framebuffer-' + variant)
    else:
        directory = root / variant
        directory.mkdir()
        shutil.copyfile(args.source, directory / 'framebuffer.c')
        launcher = [x for x in args.launcher.split(';') if x]
        run(launcher + [args.compiler, '-std=c99', '-Wall', '-Wextra', '-Werror'] + cflags +
            ['-c', 'framebuffer.c', '-o', 'framebuffer.o'], cwd=directory)
        libs = shlex.split(run([args.pkg_config, '--libs'] +
                               (['--static'] if variant == 'static' else []) + ['sixel-screen']))
        if variant == 'static':
            libs = [str(libdir / 'libsixel-screen.a') if x == '-lsixel-screen' else x for x in libs]
        executable = directory / 'framebuffer'
        run([args.compiler, 'framebuffer.o', '-o', executable] + libs +
            ['-Wl,-rpath,' + str(libdir)], cwd=directory)
    dynamic = run([args.readelf, '-d', executable])
    assert bool(re.search(r'\(NEEDED\).*\[libsixel-screen\.so', dynamic)) == (variant == 'shared')
    for mode in ('plain', 'plus', 'checksum', 'unsupported', 'silent'):
        attached(executable, variant, mode)
    if args.prebuilt_root:
        for block in ('run', 'checksum'):
            command = documented[variant, block]
            assert run(command, cwd=args.prebuilt_root) == ''
            report = (args.prebuilt_root / command[-1]).read_text()
            assert report == ('fallback absent-tty\n' if block == 'run' else '') + checksum_line
    else:
        assert run([executable, 'terminal']) + '\n' == checksum_line
        assert run([executable, 'checksum']) + '\n' == checksum_line
    cases.append(dict(name=variant + '-redirected', exit=0, failures=0))

(root / 'summary.json').write_text(json.dumps(dict(cases=cases, failures=0,
    checksum=checksum_line.strip(), consumers=2, heldOperations=0), indent=2) + '\n')
print(f'launch_matrix: {len(cases)} cases, 2 installed variants, 0 failures; 0 held operations; {root}')
