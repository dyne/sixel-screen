# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Dyne.org foundation
# Designed, written and maintained by Denis Roio <jaromil@dyne.org>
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
             'nm', 'libdir', 'version', 'dependency-pcdir', 'dependency-libdir'):
    parser.add_argument('--' + name, required=True)
args = parser.parse_args()
root = Path(tempfile.mkdtemp(prefix='install-consumer-',
                            dir=Path(args.build).resolve()))
prefix = root / 'prefix'
records = []
env = dict(os.environ)
env['PKG_CONFIG_LIBDIR'] = os.pathsep.join((str(prefix / args.libdir / 'pkgconfig'),
                                         args.dependency_pcdir))
env.pop('PKG_CONFIG_PATH', None)
# The package DSO is found through the consumer's rpath. Only the explicit
# isolated dependency may use runtime search configuration.
env['LD_LIBRARY_PATH'] = args.dependency_libdir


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
assert (prefix / 'include').resolve() in [Path(flag[2:]).resolve()
    for flag in cflags if flag.startswith('-I')], cflags
source = '''#include <sixel-screen.h>
#include <stdio.h>
#include <string.h>
int main(void) {
    sixel_screen_event event;
    const char *version = sixel_screen_version();
    if (!version || strcmp(version, SIXEL_SCREEN_VERSION)) return 1;
    if (sixel_screen_poll_event(NULL, 0, &event) != SIXEL_SCREEN_INVALID_ARGUMENT) return 2;
    if (sixel_screen_close(NULL) != SIXEL_SCREEN_OK) return 3;
    if (sixel_screen_present(NULL, NULL) != SIXEL_SCREEN_INVALID_ARGUMENT) return 4;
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
    if variant == 'static':
        assert any(x.startswith('libsixel.so') for x in needed[variant]), needed
        assert any(x.startswith('libz.so') for x in needed[variant]), needed

# Resolve exported targets from an external CMake project as well. In
# particular the static target must rediscover its private PkgConfig target.
for variant in ('shared', 'static'):
    directory = root / ('cmake-' + variant)
    directory.mkdir()
    (directory / 'consumer.c').write_text(source)
    target = 'sixel-screen-static' if variant == 'static' else 'sixel-screen'
    (directory / 'CMakeLists.txt').write_text('''cmake_minimum_required(VERSION 3.16)
project(consumer C)
find_package(sixel-screen CONFIG REQUIRED)
add_executable(consumer consumer.c)
target_link_libraries(consumer PRIVATE sixel-screen::''' + target + ''')
''')
    run([args.cmake, '-S', directory, '-B', directory / 'build',
         '-DCMAKE_PREFIX_PATH=' + str(prefix),
         '-DCMAKE_C_COMPILER=' + args.compiler,
         '-DCMAKE_C_COMPILER_LAUNCHER=' + args.launcher,
         '-DCMAKE_BUILD_RPATH=' + str(libdir)])
    run([args.cmake, '--build', directory / 'build', '--verbose'])
    executable = directory / 'build' / 'consumer'
    assert run([executable]) == args.version
    dynamic = run([args.readelf, '-d', executable])
    needed['cmake-' + variant] = re.findall(r'\(NEEDED\).*\[(.*?)\]', dynamic)
    assert any(x.startswith('libsixel-screen.so') for x in needed['cmake-' + variant]) == (variant == 'shared')
    if variant == 'static':
        assert any(x.startswith('libsixel.so') for x in needed['cmake-' + variant])
        assert any(x.startswith('libz.so') for x in needed['cmake-' + variant])

symbols = run([args.nm, '-D', '--defined-only', libdir / 'libsixel-screen.so'])
shared_dynamic = run([args.readelf, '-d', libdir / 'libsixel-screen.so'])
assert re.search(r'\(NEEDED\).*\[libsixel\.so\.', shared_dynamic), shared_dynamic
assert re.search(r'\(NEEDED\).*\[libz\.so\.', shared_dynamic), shared_dynamic
assert '(RPATH)' not in shared_dynamic and '(RUNPATH)' not in shared_dynamic, shared_dynamic
for metadata in [libdir / 'pkgconfig' / 'sixel-screen.pc',
                 *sorted((libdir / 'cmake' / 'sixel-screen').glob('*.cmake'))]:
    # Installed metadata names its dependency; it must not bind consumers to
    # this test's scratch dependency installation or source/build tree.
    text = metadata.read_text()
    assert str(Path(args.build).resolve()) not in text, metadata
    assert args.dependency_libdir not in text, metadata
exported = [line.split()[-1] for line in symbols.splitlines() if line.split()]
assert exported == ['sixel_screen_close', 'sixel_screen_get_capabilities',
                    'sixel_screen_open', 'sixel_screen_poll_event',
                    'sixel_screen_present',
                    'sixel_screen_version'], exported
archive = run([args.nm, '--defined-only', libdir / 'libsixel-screen.a'])
assert 'sixel_screen_version' in archive
summary = dict(version=version, needed=needed, shared_exports=exported,
               private_dependencies='libsixel and zlib (encoder objects linked in static consumers)',
               consumers=4, failures=0)
(root / 'summary.json').write_text(json.dumps(summary, indent=2) + '\n')
print(json.dumps(summary))
