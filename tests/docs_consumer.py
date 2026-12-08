# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Dyne.org foundation
# Designed, written and maintained by Denis Roio <jaromil@dyne.org>
"""Execute guide blocks, then drive those exact installed-consumer binaries."""
import argparse
import datetime
import hashlib
import json
import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import sys
import tempfile

parser = argparse.ArgumentParser()
for name in ('build', 'source', 'cmake', 'compiler', 'launcher', 'pkg-config',
             'readelf', 'libdir', 'dependency-pcdir', 'dependency-libdir'):
    parser.add_argument('--' + name, required=True)
args = parser.parse_args()
source = Path(args.source).resolve().parent.parent
guide = source / 'docs/adopting.md'
text = guide.read_text()
binary_dir = Path(args.build).resolve()
# A normal `-B build` can be inside the checkout. The consumer must still
# exercise an external installation; retain its absolute evidence path below.
external = binary_dir != source and source not in binary_dir.parents
root = Path(tempfile.mkdtemp(prefix='docs-consumer-',
                           dir=binary_dir if external else None)).resolve()
consumer = root / 'consumer'
prefix = root / 'prefix'
records = []
env = dict(os.environ)
env.update(SOURCE=str(source), BUILD=str(root / 'build'), PREFIX=str(prefix),
           CONSUMER=str(consumer), CC=args.compiler,
           CCACHE=args.launcher if ';' not in args.launcher else '',
           PKG_CONFIG_PATH=args.dependency_pcdir,
           LD_LIBRARY_PATH=args.dependency_libdir)
# Omit the guide's optional single-executable launcher for CMake launcher lists.
env.pop('PKG_CONFIG_LIBDIR', None)


def run(command, cwd=root):
    started = datetime.datetime.now(datetime.timezone.utc).isoformat()
    result = subprocess.run(list(map(str, command)), cwd=cwd, env=env,
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    log = root / f'command-{len(records):02d}.log'
    log.write_bytes(result.stdout)
    records.append(dict(command=list(map(str, command)), cwd=str(cwd),
                        exit=result.returncode, startedAt=started,
                        observedAt=datetime.datetime.now(datetime.timezone.utc).isoformat(),
                        log=str(log), bytes=len(result.stdout),
                        sha256=hashlib.sha256(result.stdout).hexdigest()))
    (root / 'commands.json').write_text(json.dumps(records, indent=2) + '\n')
    assert result.returncode == 0, (command, log, result.stdout[-2048:].decode(errors='replace'))
    return result.stdout.decode()


blocks = {}
for name in ('install', 'consumer', 'shared', 'static', 'run', 'checksum'):
    matches = re.findall(r'<!-- docs:' + name + r' -->\n```bash\n(.*?)\n```', text, re.S)
    assert len(matches) == 1, name
    blocks[name] = matches[0]
assert text.count('```bash') == len(blocks), 'unexercised runnable guide block'
# Catch public declarations omitted from the linked index. This complements
# compilation; prose semantics are still reviewed against the current header.
symbols = sorted(set(re.findall(r'\b(?:sixel_screen_[a-z_]+|SIXEL_SCREEN_[A-Z0-9_]+)\b',
                               (source / 'include/sixel-screen.h').read_text())))
index = (source / 'docs/api.md').read_text()
missing = [symbol for symbol in symbols if not re.search(r'\b' + symbol + r'\b', index)]
assert not missing, ('public symbols absent from API index', missing)

# Check the published navigation, including relative cross-document anchors.
# This repository uses inline Markdown links and ordinary heading anchors.
links = []
for document in (source / 'README.md', guide, source / 'docs/api.md',
                 source / 'tests/INTEROPERABILITY.md'):
    for destination in re.findall(r'\[[^\]]+\]\(([^)]+)\)', document.read_text()):
        if destination.startswith(('https://', 'http://', 'mailto:')):
            continue
        relative, separator, anchor = destination.partition('#')
        target = (document.parent / relative).resolve() if relative else document
        assert target.is_file(), ('broken documentation link', document, destination)
        if separator:
            assert target.suffix == '.md', ('unsupported anchor target', target)
            body = re.sub(r'```.*?```', '', target.read_text(), flags=re.S)
            headings = re.findall(r'^#{1,6}\s+(.+)$', body, re.M)
            anchors = [re.sub(r'\s+', '-', re.sub(r'[^\w\-\s]', '', h.lower()))
                       for h in headings]
            assert anchor in anchors, ('broken documentation anchor', document, destination)
        links.append(dict(document=str(document), destination=destination))

script = root / 'documented-build.bash'
script.write_text('set -euxo pipefail\n' + '\n'.join(blocks[name] for name in
                  ('install', 'consumer', 'shared', 'static')) + '\n')
run(['bash', '-n', script])
run(['bash', script])
assert root != source and root not in source.parents and source not in consumer.parents
assert (consumer / 'framebuffer.c').read_bytes() == Path(args.source).read_bytes()
env['PKG_CONFIG_PATH'] = os.pathsep.join((str(prefix / 'lib/pkgconfig'), args.dependency_pcdir))
linkage = []
ldd = shutil.which('ldd')
assert ldd, 'Linux installed-consumer checks require ldd'
for variant in ('shared', 'static'):
    executable = consumer / ('framebuffer-' + variant)
    dynamic = run([args.readelf, '-d', executable], cwd=consumer)
    assert bool(re.search(r'\(NEEDED\).*\[libsixel-screen\.so', dynamic)) == (variant == 'shared')
    resolved = run([ldd, executable], cwd=consumer)
    assert 'not found' not in resolved
    dependency = re.search(r'\blibsixel\.so\S*\s+=>\s+(\S+)', resolved)
    assert dependency, ('libsixel resolution missing', resolved)
    dependency_path = Path(dependency[1]).resolve()
    assert dependency_path.is_file()
    assert Path(args.dependency_libdir).resolve() in dependency_path.parents
    linkage.append(dict(variant=variant, executable=str(executable),
                        sha256=hashlib.sha256(executable.read_bytes()).hexdigest(),
                        sixelScreenShared=variant == 'shared', dependenciesResolved=True,
                        libsixel=str(dependency_path)))

command = [sys.executable, source / 'tests/launch_matrix.py']
for name in ('source', 'cmake', 'compiler', 'launcher', 'pkg-config', 'readelf',
             'dependency-pcdir', 'dependency-libdir'):
    command += ['--' + name, getattr(args, name.replace('-', '_'))]
command += ['--build', root, '--libdir', 'lib', '--prebuilt-root', consumer, '--guide', guide]
pty_result = run(command)
match = re.search(r'; ([^;\n]*launch-matrix-[^;\n]+)\n?$', pty_result)
assert match, pty_result
pty_root = Path(match[1])
pty_summary = json.loads((pty_root / 'summary.json').read_text())
assert len(pty_summary['cases']) == 12 and pty_summary['failures'] == 0
(root / 'summary.json').write_text(json.dumps(dict(
    guide=dict(path=str(guide), sha256=hashlib.sha256(guide.read_bytes()).hexdigest()),
    index=dict(path=str(source / 'docs/api.md'), symbols=len(symbols)),
    blocks=list(blocks), links=links, linkage=linkage, ptyEvidence=str(pty_root),
    cases=12, failures=0, heldOperations=0), indent=2) + '\n')
print(f'docs_consumer: 6 exact guide blocks, {len(symbols)} indexed symbols, '
      f'{len(links)} relative links, 2 installed variants, 12 PTY/fallback cases, 0 failures; {root}')
