#!/usr/bin/env python3
# /// script
# requires-python = ">=3.12"
# dependencies = ["pyelftools==0.33", "zstandard==0.25.0"]
# ///
"""Pack the libraries of desktop Linux that engines of games need on Android.

A program that was built for desktop Linux wants its C library, a display and sound. The C library is the one of
termux-pacman, which knows what Android refuses. Everything else is from conda-forge, unchanged. The packages are listed
with their checksums in `packages.json`, and only what is needed is taken out of them.
The result is one archive for each processor with the libraries, their licences and where they are from.

Example: uv run glibc/pack.py --abi arm64-v8a --work build/glibc-libraries
             --output build/engines
"""

from __future__ import annotations

import argparse
import hashlib
import io
import json
import logging
import posixpath
import tarfile
import urllib.request
import zipfile
from collections.abc import Iterator
from dataclasses import dataclass
from pathlib import Path, PurePosixPath

import zstandard
from elftools.elf.elffile import ELFFile

LOGGER = logging.getLogger("pack_glibc_libraries")

RECIPE = Path(__file__).resolve().parent
DOWNLOAD_TIMEOUT_SECONDS = 120
USER_AGENT = "glibc-libraries/1.0"
# Why: ZIP has no time before this one, and the same packages shall give the same archive.
ARCHIVE_TIME = (1980, 1, 1, 0, 0, 0)

LOADERS = {"arm64-v8a": "ld-linux-aarch64.so.1", "x86_64": "ld-linux-x86-64.so.2"}
# What programs load by name while they run. All that these are linked with comes with them.
LOADED_BY_NAME = (
    "libEGL.so.1",
    "libEGL_mesa.so.0",
    "libGL.so.1",
    "libGLESv2.so.2",
    "libpulse-simple.so.0",
    "libpulse.so.0",
    "libwayland-client.so.0",
    "libwayland-cursor.so.0",
    "libwayland-egl.so.1",
    "libxkbcommon.so.0",
)
# Older programs are linked with parts of the C library that are empty today.
OF_THE_C_LIBRARY = (
    "libc.so.6",
    "libdl.so.2",
    "libm.so.6",
    "libpthread.so.0",
    "librt.so.1",
    "libutil.so.1",
)
# Tells the library for EGL which driver there is.
DRIVER = {
    "file_format_version": "1.0.0",
    "ICD": {"library_path": "libEGL_mesa.so.0"},
}


@dataclass(frozen=True)
class Package:
    url: str
    sha256: str
    licence: str
    # Where its source is, when its maker does not say it in the package.
    source: str | None = None
    # Names of files beside the list, for a package that brings none.
    licence_texts: tuple[str, ...] = ()

    @property
    def file_name(self) -> str:
        return PurePosixPath(self.url).name

    def fetch(self, work: Path) -> bytes:
        """Downloads it when it is not there."""
        kept = work / self.file_name
        if not kept.exists():
            LOGGER.info("Downloading %s", self.url)
            asked = urllib.request.Request(self.url, headers={"User-Agent": USER_AGENT})
            with urllib.request.urlopen(
                asked, timeout=DOWNLOAD_TIMEOUT_SECONDS
            ) as answer:
                kept.write_bytes(answer.read())
        content = kept.read_bytes()
        found = hashlib.sha256(content).hexdigest()
        if found != self.sha256:
            raise ValueError(f"{kept} has the checksum {found}, not {self.sha256}")
        return content


class Unpacked:
    """The libraries of a package, by the names that programs ask for, and its licences."""

    def __init__(self, package: Package, content: bytes) -> None:
        self.package = package
        self._files: dict[str, bytes] = {}
        self._links: dict[str, str] = {}
        for archive in tar_files(package, content):
            for member in archive:
                name = posixpath.normpath(member.name)
                if member.issym():
                    target = posixpath.join(posixpath.dirname(name), member.linkname)
                    self._links[name] = posixpath.normpath(target)
                elif member.islnk():
                    self._links[name] = posixpath.normpath(member.linkname)
                elif member.isfile() and is_wanted(name):
                    self._files[name] = archive.extractfile(member).read()

    def libraries(self) -> dict[str, bytes]:
        """Also those in folders of `lib`, which their users find by a path of their own."""
        names = [
            name
            for name in (*self._files, *self._links)
            if ".so" in posixpath.basename(name) and "/lib/" in f"/{name}"
        ]
        found: dict[str, bytes] = {}
        # Why the shorter paths first: what lies directly in `lib` is what everybody gets.
        for name in sorted(names, key=lambda name: (name.count("/"), name)):
            if content := self._content(name):
                found.setdefault(posixpath.basename(name), content)
        return found

    def _content(self, name: str) -> bytes | None:
        """What a name leads to. A link can lead out of the package."""
        seen = set()
        while name in self._links and name not in seen:
            seen.add(name)
            name = self._links[name]
        return self._files.get(name)

    def licences(self) -> dict[str, bytes]:
        own = {
            posixpath.basename(name): content
            for name, content in self._files.items()
            if "/licenses/" in f"/{name}"
        }
        given = {
            name: (RECIPE / "licenses" / name).read_bytes()
            for name in self.package.licence_texts
        }
        return own | given


def is_wanted(name: str) -> bool:
    return ".so" in posixpath.basename(name) or "/licenses/" in f"/{name}"


def tar_files(package: Package, content: bytes) -> Iterator[tarfile.TarFile]:
    """A package of conda-forge is a ZIP with two of them, one of termux-pacman is one itself."""
    if not package.file_name.endswith(".conda"):
        with tarfile.open(fileobj=io.BytesIO(content)) as archive:
            yield archive
        return
    with zipfile.ZipFile(io.BytesIO(content)) as packed:
        for name in packed.namelist():
            if name.endswith(".tar.zst"):
                reader = zstandard.ZstdDecompressor().stream_reader(packed.open(name))
                with tarfile.open(
                    fileobj=io.BytesIO(reader.read()), mode="r:"
                ) as archive:
                    yield archive


def linked_with(library: bytes) -> list[str]:
    dynamic = ELFFile(io.BytesIO(library)).get_section_by_name(".dynamic")
    if dynamic is None:
        return []
    return [tag.needed for tag in dynamic.iter_tags("DT_NEEDED")]


def needed_files(packages: list[Unpacked], abi: str) -> dict[str, bytes]:
    """Every library that a program can want, and the licences of the packages that they are from."""
    owners: dict[str, tuple[Unpacked, bytes]] = {}
    for package in packages:
        for name, content in package.libraries().items():
            owners.setdefault(name, (package, content))

    files: dict[str, bytes] = {}
    left = [LOADERS[abi], *OF_THE_C_LIBRARY, *LOADED_BY_NAME]
    used: list[Unpacked] = []
    while left:
        name = left.pop()
        if f"lib/{name}" in files:
            continue
        if name not in owners:
            raise FileNotFoundError(f"no package has {name}")
        owner, content = owners[name]
        files[f"lib/{name}"] = content
        left += linked_with(content)
        if owner not in used:
            used.append(owner)

    for package in used:
        name = package.package.file_name
        texts = package.licences()
        if not texts:
            raise FileNotFoundError(f"{name} brings no text of its licence")
        files |= {f"licenses/{name}/{text}": texts[text] for text in texts}
    files["driver.json"] = json.dumps(DRIVER, indent=2).encode()
    files["BUILT-FROM.txt"] = built_from([package.package for package in used])
    return files


def built_from(packages: list[Package]) -> bytes:
    lines = [
        "Libraries of desktop Linux for engines of games, taken unchanged from:",
        "",
    ]
    for package in sorted(packages, key=lambda package: package.file_name):
        lines += [package.url, f"  SHA-256: {package.sha256}", f"  {package.licence}"]
        if package.source:
            lines.append(f"  Source: {package.source}")
    return ("\n".join(lines) + "\n").encode()


def pack(files: dict[str, bytes], target: Path) -> None:
    target.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(target, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as archive:
        for name, content in sorted(files.items()):
            entry = zipfile.ZipInfo(name, ARCHIVE_TIME)
            entry.compress_type = zipfile.ZIP_DEFLATED
            archive.writestr(entry, content)
    digest = hashlib.sha256(target.read_bytes()).hexdigest()
    unpacked = sum(map(len, files.values()))
    LOGGER.info(
        "%s: %d bytes, %d unpacked, SHA-256 %s",
        target,
        target.stat().st_size,
        unpacked,
        digest,
    )


def parse_arguments() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--abi", choices=LOADERS, required=True)
    parser.add_argument("--work", type=Path, required=True, help="kept between runs")
    parser.add_argument("--output", type=Path, required=True)
    return parser.parse_args()


def main() -> None:
    logging.basicConfig(level=logging.INFO, format="%(asctime)s %(message)s")
    arguments = parse_arguments()
    arguments.work.mkdir(parents=True, exist_ok=True)
    listed = json.loads((RECIPE / "packages.json").read_text(encoding="utf-8"))
    packages = [Package(**package) for package in listed["packages"][arguments.abi]]
    unpacked = [
        Unpacked(package, package.fetch(arguments.work)) for package in packages
    ]
    files = needed_files(unpacked, arguments.abi)
    for name, content in sorted(files.items()):
        if name.startswith("lib/"):
            LOGGER.info("%10d %s", len(content), name)
    name = f"glibc-libraries-{listed['version']}-android-{arguments.abi}.zip"
    pack(files, arguments.output / name)


if __name__ == "__main__":
    main()
