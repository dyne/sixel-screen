# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Dyne.org foundation
# Designed, written and maintained by Denis Roio <jaromil@dyne.org>
"""Extract release assets as a user would and check their installed layout."""

from pathlib import Path
import sys
import tarfile
import tempfile

repo = Path(__file__).resolve().parents[1]
version, directory = sys.argv[1:]
packages = {
    "sixel-screen_linux-portable": ("linux-x86_64", "linux-musl-x86_64", "linux-musl-arm_64",
                       "linux-musl-arm_hf", "linux-musl-riscv_64"),
    "sixel-screen_macos-arm64": (".",),
    "sixel-screen_windows-cygwin-x86_64": (".",),
}
assert {p.name for p in Path(directory).glob("*.tar.gz")} == {n + ".tar.gz" for n in packages}
for name, targets in packages.items():
    with tempfile.TemporaryDirectory() as tmp:
        with tarfile.open(Path(directory) / (name + ".tar.gz")) as archive:
            archive.extractall(tmp, filter="data")
        root = Path(tmp) / name
        assert list(Path(tmp).iterdir()) == [root] and root.is_dir(), name
        assert (root / "VERSION").read_bytes() == f"{version}\n".encode("ascii"), name
        for path in ["LICENSE", "README.md", "include/sixel-screen.h", "tests/INTEROPERABILITY.md",
                     *(p.relative_to(repo) for d in ("docs", "examples") for p in (repo / d).rglob("*") if p.is_file())]:
            assert (root / path).read_bytes() == (repo / path).read_bytes(), (name, path)
        assert f'"{version}"' in (root / "include/sixel-screen-version.h").read_text()
        for target in targets:
            prefix = root / target
            exe = "framebuffer.exe" if "windows" in name else "framebuffer"
            for path in ("bin/" + exe, "lib/libsixel-screen.a", "include/sixel.h",
                         "include/sixel-screen.h", "include/sixel-screen-version.h",
                         "share/licenses/sixel-screen/LICENSE", "share/licenses/libsixel/LICENSE"):
                assert (prefix / path).stat().st_size > 0, (name, target, path)
            assert (prefix / "share/licenses/sixel-screen/LICENSE").read_bytes() == (root / "LICENSE").read_bytes()
            assert (prefix / "include/sixel-screen.h").read_bytes() == (root / "include/sixel-screen.h").read_bytes()
            if "musl" in target:
                assert (prefix / "share/licenses/musl-sdk/musl.txt").is_file()
            for link in prefix.rglob("*"):
                if link.is_symlink():
                    assert link.resolve(strict=True).is_relative_to(prefix), link
    print(f"{name}: verified extraction and {len(targets)} install prefix(es)")
