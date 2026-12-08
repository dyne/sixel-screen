# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Dyne.org foundation
# Designed, written and maintained by Denis Roio <jaromil@dyne.org>
"""Explicit Linux live smoke: Xvfb, XTerm, sixel-desktop and owned loopback SSH.

Not part of the portable CTest gate. Needs Python Xlib (including XTEST),
Xvfb with fixed fonts, ssh-keygen, sshd, and the two receiver executables.
All servers bind local resources and all processes are reaped.
"""
import argparse
import datetime
import getpass
import hashlib
import json
import os
from pathlib import Path
import shlex
import signal
import socket
import subprocess
import sys
import time
from Xlib import X, XK, display
from Xlib.ext import xtest

parser = argparse.ArgumentParser(description=__doc__)
for name in ('xterm', 'desktop', 'example', 'evidence', 'font-path', 'dependency-libdir'):
    parser.add_argument('--' + name, required=True)
parser.add_argument('--sshd', default='/usr/sbin/sshd')
parser.add_argument('--sshd-session')
parser.add_argument('--sshd-auth')
parser.add_argument('--fail-after-open', choices=('xterm', 'sixel-desktop'))
args = parser.parse_args()
root = Path(args.evidence).resolve()
root.mkdir(parents=True, exist_ok=True)
processes, commands, results = [], [], []
connection = None


def launch(command, name, env=None, pass_fds=()):
    log = (root / (name + '.log')).open('wb')
    process = subprocess.Popen(list(map(str, command)), cwd=root, env=env,
                               stdout=log, stderr=log, pass_fds=pass_fds)
    log.close()
    processes.append(process)
    commands.append(dict(command=list(map(str, command)), cwd=str(root), pid=process.pid,
                         startedAt=datetime.datetime.now(datetime.timezone.utc).isoformat()))
    return process


def wait(predicate, label, timeout=8):
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        value = predicate()
        if value: return value
        time.sleep(.02)
    raise AssertionError(label + ' deadline')


def report(path):
    return path.read_text() if path.exists() else ''


def process_state(pid):
    try:
        fields = Path(f'/proc/{pid}/stat').read_text().rsplit(')', 1)[1].split()
        return dict(pid=pid, parent=int(fields[1]), state=fields[0], start=fields[19])
    except (FileNotFoundError, ProcessLookupError):
        return None


def descendants():
    states = [process_state(int(p.name)) for p in Path('/proc').iterdir() if p.name.isdigit()]
    owned = {p.pid for p in processes}
    while True:
        added = {s['pid'] for s in states if s and s['parent'] in owned} - owned
        if not added: break
        owned.update(added)
    return [s for s in states if s and s['pid'] in owned]


def still_running(item):
    current = process_state(item['pid'])
    return current and current['start'] == item['start'] and current['state'] != 'Z'


def window_named(name):
    for window in connection.screen().root.query_tree().children:
        if window.get_wm_name() == name: return window


def pixels(window, path):
    geometry = window.get_geometry()
    image = window.get_image(0, 0, geometry.width, geometry.height, X.ZPixmap, 0xffffffff)
    assert image.depth == 24 and len(image.data) == geometry.width * geometry.height * 4
    raw = image.data
    rgb = b''.join(bytes((raw[i+2], raw[i+1], raw[i])) for i in range(0, len(raw), 4))
    path.write_bytes(f'P6\n{geometry.width} {geometry.height}\n255\n'.encode() + rgb)
    return geometry.width, geometry.height, rgb


def compare_scene(window, name):
    def matching():
        width, height, rgb = pixels(window, root / (name + '.ppm'))
        # Locate the unscaled CPU scene in the terminal viewport. Ignore the
        # top-left cell where a receiver may composite its native text cursor.
        first = bytes((255, 0, 0))
        for y in range(min(height - 24, 80) + 1):
            for x in range(min(width - 32, 80) + 1):
                at = (y*width+x+8)*3
                if max(abs(a-b) for a,b in zip(rgb[at:at+3], first)) > 8: continue
                difference = 0
                for yy in range(24):
                    for xx in range(32):
                        if xx < 8 and yy < 16: continue
                        color = (xx // 8 + yy // 6) % 8
                        offset = ((y+yy)*width+x+xx)*3
                        for channel, bit in enumerate((1,2,4)):
                            difference = max(difference, abs(rgb[offset+channel] - (255 if color & bit else 0)))
                    if difference > 8: break
                if difference <= 8:
                    return dict(origin=[x,y], maxChannelError=difference,
                                comparedPixels=32*24-8*16,
                                cursorExcludedPixels=8*16,
                                screenshotSha256=hashlib.sha256((root/(name+'.ppm')).read_bytes()).hexdigest())
        return None
    return wait(matching, name + ' pixels')


def key(window, name):
    window.set_input_focus(X.RevertToParent, X.CurrentTime)
    code = connection.keysym_to_keycode(XK.string_to_keysym(name))
    xtest.fake_input(connection, X.KeyPress, code)
    xtest.fake_input(connection, X.KeyRelease, code)
    connection.sync()


def exercise(process, title, path, name, expected_features):
    window = wait(lambda: window_named(title), name + ' window')
    wait(lambda: 'open ' in report(path), name + ' negotiation')
    opening = next(line for line in report(path).splitlines() if line.startswith('open '))
    assert opening.split()[1] == str(expected_features), opening
    if args.fail_after_open == name:
        raise RuntimeError('injected failure after ' + name + ' open')
    scene = compare_scene(window, name)
    key(window, 'a')
    key(window, 'Up')
    wait(lambda: 'text 0 61\n' in report(path) and 'key 0 4\n' in report(path), name + ' keys')
    geometry = window.get_geometry()
    xtest.fake_input(connection, X.MotionNotify, x=geometry.x + 30, y=geometry.y + 35)
    xtest.fake_input(connection, X.ButtonPress, 1)
    xtest.fake_input(connection, X.ButtonRelease, 1)
    connection.sync()
    wait(lambda: 'mouse ' in report(path), name + ' mouse')
    window.configure(width=720, height=480)
    connection.sync()
    wait(lambda: 'resize ' in report(path), name + ' resize')
    resized = compare_scene(window, name + '-resized')
    key(window, 'q')
    assert process.wait(timeout=6) == 0, name + ' exit'
    assert 'close 0\n' in report(path), report(path)
    results.append(dict(receiver=name, features=expected_features, firstFrame=scene,
                        resizedFrame=resized, keyboard=True, mouse=True, resize=True,
                        cleanExit=True, report=str(path), exit=0,
                        observedAt=datetime.datetime.now(datetime.timezone.utc).isoformat()))


try:
    number = root / 'display'
    with number.open('wb') as descriptor:
        server = launch(['Xvfb', '-displayfd', str(descriptor.fileno()), '-screen', '0',
                         '1000x800x24', '-nolisten', 'tcp', '-ac', '-fp', args.font_path],
                        'xvfb', pass_fds=(descriptor.fileno(),))
    display_name = ':' + wait(lambda: report(number).strip(), 'Xvfb display')
    connection = display.Display(display_name)
    env = dict(os.environ, DISPLAY=display_name, SDL_VIDEODRIVER='x11',
               LD_LIBRARY_PATH=args.dependency_libdir,
               XDG_CACHE_HOME=str(root/'cache'), MESA_SHADER_CACHE_DIR=str(root/'cache/mesa'))
    path = root / 'xterm.report'
    terminal = launch([args.xterm, '-geometry', '80x25', '-fn', 'fixed',
        '-xrm', '*decTerminalID: vt340', '-xrm', '*allowWindowOps: true',
        '-xrm', '*disallowedWindowOps: SetSelection', '-xrm', '*scrollBar: false',
        '-title', 'sixel-screen-interop', '-e', sys.executable,
        str(Path(__file__).with_name('terminal_capture.py')), str(root/'xterm.wire'),
        args.example, 'terminal', '--report', path], 'xterm', env=env)
    exercise(terminal, 'sixel-screen-interop', path, 'xterm', 0)
    # The actual desktop executable connects only to this owned local server.
    for key_name in ('host', 'identity'):
        result = subprocess.run(['ssh-keygen', '-q', '-t', 'ed25519', '-N', '', '-f', str(root/key_name)],
                                capture_output=True)
        assert result.returncode == 0, result.stderr
    with socket.socket() as sock:
        sock.bind(('127.0.0.1', 0)); port = sock.getsockname()[1]
    config = root/'sshd_config'
    config.write_text(f'''Port {port}
ListenAddress 127.0.0.1
HostKey {root / 'host'}
PidFile {root / 'sshd.pid'}
AuthorizedKeysFile {root / 'identity.pub'}
StrictModes no
PasswordAuthentication no
KbdInteractiveAuthentication no
UsePAM no
PermitRootLogin no
AllowUsers {getpass.getuser()}
''')
    with config.open('a') as sink:
        for option, value in (('SshdSessionPath', args.sshd_session), ('SshdAuthPath', args.sshd_auth)):
            if value: sink.write(f'{option} {value}\n')
    daemon = launch([args.sshd, '-D', '-e', '-f', config], 'sshd')
    def listening():
        try:
            with socket.create_connection(('127.0.0.1',port), timeout=.1): return True
        except OSError: return False
    wait(listening, 'local SSH listener')
    public = (root/'host.pub').read_text().split()[:2]
    known = root/'known_hosts'
    known.write_text(f'[127.0.0.1]:{port} ' + ' '.join(public) + '\n')
    path = root/'desktop.report'
    remote = ' '.join(shlex.quote(x) for x in ['env', 'LD_LIBRARY_PATH='+args.dependency_libdir,
                                              args.example, 'terminal', '--report', str(path)])
    desktop = launch([args.desktop, getpass.getuser()+'@127.0.0.1', '--port', str(port),
        '--identity', root/'identity', '--known-hosts', known, '--command', remote,
        '--sixel-plus', '--record-host', root/'desktop.wire', '--replies', root/'desktop.replies',
        '--size', '640x400', '--session-report', root/'desktop-session.json'], 'desktop', env=env)
    exercise(desktop, 'sixel-desktop', path, 'sixel-desktop', 23)
finally:
    owned = descendants()
    if connection:
        connection.close()
        connection = None
    for process in reversed(processes):
        if process.poll() is None: process.terminate()
        try: process.wait(timeout=3)
        except subprocess.TimeoutExpired: process.kill(); process.wait(timeout=3)
    for item, process in zip(commands, processes): item['exit'] = process.returncode
    # Descendant identities are captured while parents are still owned. Do not
    # signal a recycled PID; settle PTY children and local SSH sessions too.
    for signum in (signal.SIGTERM, signal.SIGKILL):
        for item in owned:
            if still_running(item):
                try: os.kill(item['pid'], signum)
                except ProcessLookupError: pass
        end = time.monotonic() + 2
        while any(still_running(item) for item in owned) and time.monotonic() < end:
            time.sleep(.02)
    remaining = [item['pid'] for item in owned if still_running(item)]
    for key_name in ('host', 'identity'):
        (root/key_name).unlink(missing_ok=True)
    (root/'commands.json').write_text(json.dumps(commands, indent=2)+'\n')
    (root/'summary.json').write_text(json.dumps(dict(receivers=results,
        executed=len(results), failed=2-len(results), skipped=0, processesReaped=True,
        descendantsSettled=not remaining, remainingPids=remaining,
        privateKeysRemoved=True), indent=2)+'\n')
    assert not remaining, remaining
print('live_receivers: 2 passed, 0 failed, 0 skipped; all processes reaped')
