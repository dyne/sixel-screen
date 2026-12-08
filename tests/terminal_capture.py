# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Dyne.org foundation
# Designed, written and maintained by Denis Roio <jaromil@dyne.org>
"""Run an app under the actual terminal, retaining host bytes and forwarding size."""
import errno
import fcntl
import os
import pty
import select
import signal
import sys
import termios
import tty


def interrupted(signum, frame):
    raise InterruptedError('terminal bridge interrupted')

path, *command = sys.argv[1:]
pid, master = pty.fork()
if pid == 0:
    os.execvp(command[0], command)
saved = termios.tcgetattr(0)
signal.signal(signal.SIGTERM, interrupted)
signal.signal(signal.SIGINT, interrupted)
signal.signal(signal.SIGHUP, interrupted)
status = 0
try:
    tty.setraw(0)
    last_size = None
    with open(path, 'wb', buffering=0) as capture:
        running = True
        while running:
            size = fcntl.ioctl(0, termios.TIOCGWINSZ, bytes(8))
            if size != last_size:
                fcntl.ioctl(master, termios.TIOCSWINSZ, size)
                last_size = size
            ready = select.select([0, master], [], [], .02)[0]
            for fd in ready:
                try:
                    data = os.read(fd, 65536)
                except OSError as error:
                    if error.errno != errno.EIO: raise
                    data = b''
                if not data:
                    running = False
                    break
                target = master if fd == 0 else 1
                if fd == master: capture.write(data)
                while data:
                    count = os.write(target, data)
                    data = data[count:]
except InterruptedError:
    status = 143
finally:
    if status:
        try: os.killpg(pid, signal.SIGTERM)
        except ProcessLookupError: pass
    _, child_status = os.waitpid(pid, 0)
    try: termios.tcsetattr(0, termios.TCSANOW, saved)
    except termios.error: pass
    os.close(master)
sys.exit(status or os.waitstatus_to_exitcode(child_status))
