# SPDX-License-Identifier: MIT
"""Exercise the installed package in external shared and static consumers."""
import argparse
import datetime
import hashlib
import json
import os
from pathlib import Path
import re
import shlex
import subprocess
import tempfile

parser = argparse.ArgumentParser()
for name in ('build', 'cmake', 'compiler', 'launcher', 'pkg-config', 'readelf',
             'nm', 'libdir', 'version'):
    parser.add_argument('--' + name, required=True)
args = parser.parse_args()
root = Path(tempfile.mkdtemp(prefix='install-consumer-',
                            dir=Path(args.build).resolve()))
prefix = root / 'prefix'
records = []
env = dict(os.environ)
env['PKG_CONFIG_LIBDIR'] = str(prefix / args.libdir / 'pkgconfig')
env.pop('PKG_CONFIG_PATH', None)
# Prove the installed shared consumer can locate its DSO through its own rpath.
env.pop('LD_LIBRARY_PATH', None)


def run(command, cwd=root):
    started = datetime.datetime.now(datetime.timezone.utc).isoformat()
    result = subprocess.run([str(x) for x in command], cwd=cwd, env=env,
                            text=True, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT)
    log = root / ('command-%02d.log' % (len(records) + 1))
    log.write_text(result.stdout)
    records.append(dict(command=[str(x) for x in command], cwd=str(cwd),
                        exit=result.returncode, log=str(log),
                        startedAt=started,
                        observedAt=datetime.datetime.now(datetime.timezone.utc).isoformat(),
                        bytes=log.stat().st_size,
                        sha256=hashlib.sha256(log.read_bytes()).hexdigest()))
    (root / 'commands.json').write_text(json.dumps(records, indent=2) + '\n')
    if result.returncode:
        raise RuntimeError(f'{command[0]} failed: {result.stdout}')
    return result.stdout.strip()


run([args.cmake, '--install', args.build, '--prefix', prefix])
version = run([args.pkg_config, '--modversion', 'sixel-screen'])
assert version == args.version, version
cflags = shlex.split(run([args.pkg_config, '--cflags', 'sixel-screen']))
libdir = Path(run([args.pkg_config, '--variable=libdir', 'sixel-screen'])).resolve()
assert libdir == (prefix / args.libdir).resolve(), libdir
assert all(str(prefix) in flag for flag in cflags), cflags
source = '''#include <sixel-screen.h>
#include <stdio.h>
#include <string.h>
int main(void) {
    sixel_screen_event event;
    const char *version = sixel_screen_version();
    if (!version || strcmp(version, SIXEL_SCREEN_VERSION)) return 1;
    if (sixel_screen_poll_event(NULL, 0, &event) != SIXEL_SCREEN_INVALID_ARGUMENT) return 2;
    if (sixel_screen_close(NULL) != SIXEL_SCREEN_OK) return 3;
    puts(version);
    return 0;
}
'''
needed = {}
for variant in ('shared', 'static'):
    directory = root / variant
    directory.mkdir()
    (directory / 'consumer.c').write_text(source)
    launcher = [x for x in args.launcher.split(';') if x]
    run(launcher + [args.compiler] + cflags +
        ['-c', 'consumer.c', '-o', 'consumer.o'], cwd=directory)
    options = ['--libs'] if variant == 'shared' else ['--libs', '--static']
    libs = shlex.split(run([args.pkg_config] + options + ['sixel-screen']))
    if variant == 'static':
        # Select this package's archive while preserving all private flags.
        assert '-lsixel-screen' in libs, libs
        libs = [str(libdir / 'libsixel-screen.a') if x == '-lsixel-screen'
                else x for x in libs]
    run([args.compiler, 'consumer.o', '-o', 'consumer'] + libs +
        ['-Wl,-rpath,' + str(libdir)], cwd=directory)
    assert run([directory / 'consumer'], cwd=directory) == args.version
    dynamic = run([args.readelf, '-d', directory / 'consumer'])
    needed[variant] = re.findall(r'\(NEEDED\).*\[(.*?)\]', dynamic)
    uses_shared = any(x.startswith('libsixel-screen.so') for x in needed[variant])
    assert uses_shared == (variant == 'shared'), needed

symbols = run([args.nm, '-D', '--defined-only', libdir / 'libsixel-screen.so'])
exported = [line.split()[-1] for line in symbols.splitlines() if line.split()]
assert exported == ['sixel_screen_close', 'sixel_screen_get_capabilities',
                    'sixel_screen_open', 'sixel_screen_poll_event',
                    'sixel_screen_version'], exported
archive = run([args.nm, '--defined-only', libdir / 'libsixel-screen.a'])
assert 'sixel_screen_version' in archive
summary = dict(version=version, needed=needed, shared_exports=exported,
               private_dependencies='none in this implementation',
               consumers=2, failures=0)
(root / 'summary.json').write_text(json.dumps(summary, indent=2) + '\n')
print(json.dumps(summary))
