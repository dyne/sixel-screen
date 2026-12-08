# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Dyne.org foundation
# Designed, written and maintained by Denis Roio <jaromil@dyne.org>
"""Assemble the three release archives from tested target installations."""

import argparse
from pathlib import Path
import shutil
import tarfile
import tempfile

REPO = Path(__file__).resolve().parents[1]
LINUX = ("linux-x86_64", "linux-musl-x86_64", "linux-musl-arm_64",
         "linux-musl-arm_hf", "linux-musl-riscv_64")


def assemble(version, inputs, output, platform, targets):
    name = f"sixel-screen_{platform}"
    with tempfile.TemporaryDirectory() as work:
        work = Path(work)
        root = work / name
        if len(targets) > 1:
            root.mkdir()
        for target in targets:
            with tarfile.open(inputs / f"sixel-screen-{version}-{target}.tar.gz") as archive:
                archive.extractall(work / "inputs", filter="data")
            prefix = work / "inputs" / target
            prefix.rename(root / target if len(targets) > 1 else root)

        if len(targets) > 1:
            # Shared docs link to these public headers. Dependency headers stay
            # with their target because they can differ across architectures.
            (root / "include").mkdir()
            for header in ("sixel-screen.h", "sixel-screen-version.h"):
                shutil.copy2(root / targets[0] / "include" / header, root / "include")
        (root / "VERSION").write_text(f"{version}\n", encoding="ascii")
        for file in ("README.md", "LICENSE"):
            shutil.copy2(REPO / file, root)
        for directory in ("docs", "examples"):
            shutil.copytree(REPO / directory, root / directory)
        (root / "tests").mkdir()
        shutil.copy2(REPO / "tests/INTEROPERABILITY.md", root / "tests")
        with tarfile.open(output / f"{name}.tar.gz", "w:gz") as archive:
            archive.add(root, arcname=name)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("version")
    parser.add_argument("inputs", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    assemble(args.version, args.inputs, args.output, "linux-portable", LINUX)
    for target in ("macos-arm64", "windows-cygwin-x86_64"):
        assemble(args.version, args.inputs, args.output, target, (target,))
