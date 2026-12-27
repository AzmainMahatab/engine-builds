#!/usr/bin/env python3
# /// script
# requires-python = ">=3.12"
# ///
"""Build mkxp-z, which plays games of RPG Maker XP, VX and VX Ace, for desktop Linux or Windows.

Its makers publish no releases. The source is one commit, used only when its checksum is right, and that source names
all of its libraries with their checksums or commits. The compilers and other tools are the packages of `tools.lock`, also with
checksums, in a folder of their own: nothing has to be installed. The one for Windows is a cross compiler. The result
is one archive with the program, its files, its licences and what it was built from.

OpenSSL is left out, with which the program would be under GPL-3.0-or-later. Games have no network anyway.

It runs on Linux x86_64.

Example: uv run mkxp-z/build.py --target linux-x86_64 --work build/mkxp-z --output build/engines
"""

from __future__ import annotations

import argparse
import configparser
import hashlib
import json
import logging
import os
import shutil
import subprocess
import tarfile
import urllib.request
import zipfile
from collections.abc import Iterator
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass
from pathlib import Path

LOGGER = logging.getLogger("build_mkxp_z")

RECIPE = Path(__file__).resolve().parent
VERSION = "2.4.2"
COMMIT = "a8f9d9ee331034b7778d0f6c3a5603de8b87388f"
DOWNLOAD_TIMEOUT_SECONDS = 120
# Why: ZIP has no time before this one, and the same source shall give the same archive.
ARCHIVE_TIME = (1980, 1, 1, 0, 0, 0)
UNIX = 3
PROGRAM_MODE = 0o100755
FILE_MODE = 0o100644

OPTIONS = {
    "buildtype": "release",
    "strip": "true",
    # It reads its settings from the folder that it is started in, not from its own.
    "workdir_current": "true",
    # These two would put the program under GPL-3.0-or-later.
    "openssl": "disabled",
    "extra_shaders": "disabled",
    # Every system has an OpenGL of its own.
    "angle": "disabled",
    # Linux plays sound through PulseAudio, which PipeWire answers too, or through ALSA.
    "pipewire": "disabled",
    "jack": "disabled",
    "oss": "disabled",
}


# Our changes: to the source itself, and to one of its libraries, for which it has a list of patches.
SOURCE_PATCH = "win32-wrap.patch"
LIBRARY_PATCH = "ruby-realpath.patch"
PATCHED_LIBRARY = "ruby-3.1"
LAST_PATCH = "    end-of-diff-files.patch"

# What these options leave out, and would be downloaded for nothing.
UNUSED = {
    "angle",
    "jack1",
    "openssl",
    "pipewire",
    "spirv-tools",
    "steamshim",
    "volk",
    "vulkan-headers",
    "vulkan-memory-allocator",
}
DOWNLOADS_AT_ONCE = 6

# The one library that the source takes from Git, by a tag. Why its commit instead: a tag can be moved.
GIT_LIBRARY = "sdl2_image"
GIT_TAG = "release-2.6.3"
GIT_COMMIT = "d3c6d5963dbe438bcae0e2b6f3d7cfea23d02829"


# Licences that do not lie at the top of a library: those of what it carries itself, and one in a header.
MORE_LICENCES = {
    "freetype": ("docs/FTL.TXT",),
    "libdrm": ("xf86drm.h",),
    "sdl2": ("src/hidapi/LICENSE-bsd.txt", "src/video/yuv2rgb/LICENSE"),
    "sdl2_image": (
        "external/libjxl/LICENSE",
        "external/libjxl/third_party/brotli/LICENSE",
        "external/libjxl/third_party/highway/LICENSE",
        "external/libjxl/third_party/skcms/LICENSE",
    ),
    "sdl2_sound": ("src/timidity/COPYING.artistic",),
}
# The packages of `tools.lock` that become a part of a program for Windows.
WINDOWS_RUNTIME = "mingw-w64-ucrt-x86_64-*"


@dataclass(frozen=True)
class Download:
    url: str
    sha256: str
    # Another address with the same file.
    fallback: str | None = None

    def get(self, target: Path) -> Path:
        """Downloads it when it is not there."""
        if not target.exists():
            try:
                target.write_bytes(read(self.url))
            except OSError as error:
                if self.fallback is None:
                    raise
                LOGGER.warning("%s: %s", self.url, error)
                target.write_bytes(read(self.fallback))
        found = hashlib.sha256(target.read_bytes()).hexdigest()
        if found != self.sha256:
            raise ValueError(f"{target} has the checksum {found}, not {self.sha256}")
        return target


def read(url: str) -> bytes:
    LOGGER.info("Downloading %s", url)
    request = urllib.request.Request(url, headers={"User-Agent": "library-fetch/1.0"})
    with urllib.request.urlopen(request, timeout=DOWNLOAD_TIMEOUT_SECONDS) as response:
        return response.read()


SOURCE = Download(
    f"https://github.com/mkxp-z/mkxp-z/archive/{COMMIT}.tar.gz",
    "a620d2b0b387f2180c3001f0006be84e77f6b19e837cd1d8b66705c2d5e3e482",
)
MICROMAMBA = Download(
    "https://github.com/mamba-org/micromamba-releases/releases/download/2.10.0-0/micromamba-linux-64",
    "73ffc9f5294c552c6abf3c647a014e3076a19e6dccd01286302e923a1cba9d1d",
)


@dataclass(frozen=True)
class Target:
    # What the compilers for it begin with.
    prefix: str
    system: str
    # What a program that runs without anything else may load.
    system_libraries: frozenset[str]
    compile: tuple[str, ...] = ()

    @property
    def is_windows(self) -> bool:
        return self.system == "windows"


TARGETS = {
    "linux-x86_64": Target(
        prefix="x86_64-conda-linux-gnu",
        system="linux",
        # Those of glibc. All others are loaded by name while it runs, if they are there.
        system_libraries=frozenset(
            {
                "ld-linux-x86-64.so.2",
                "libc.so.6",
                "libdl.so.2",
                "libm.so.6",
                "libpthread.so.0",
                "librt.so.1",
                "libutil.so.1",
            }
        ),
    ),
    "windows-x86_64": Target(
        prefix="x86_64-w64-mingw32",
        system="windows",
        # Windows itself has all that the program names, but for the libraries of the compiler.
        system_libraries=frozenset(),
        # Windows 7, as its makers build it.
        compile=("-D_WIN32_WINNT=0x0601",),
    ),
}
COMPILER_LIBRARIES = ("libgcc", "libstdc++", "libwinpthread", "libgomp")


def run(*command: str | Path, cwd: Path, env: dict[str, str]) -> None:
    LOGGER.info("Running %s", " ".join(str(part) for part in command))
    subprocess.run([str(part) for part in command], cwd=cwd, env=env, check=True)


def prepare_tools(work: Path) -> Path:
    """The folder with the packages of `tools.lock`, made once."""
    lock = RECIPE / "tools.lock"
    tools = work / "tools"
    made_from = tools / "tools.lock"
    if made_from.exists() and made_from.read_bytes() == lock.read_bytes():
        return tools
    if tools.exists():
        shutil.rmtree(tools)
    program = MICROMAMBA.get(work / "micromamba")
    program.chmod(0o755)
    env = os.environ | {"MAMBA_ROOT_PREFIX": str(work / "mamba")}
    create = (
        "create",
        "--yes",
        "--quiet",
        "--no-rc",
        "--prefix",
        tools,
        "--file",
        lock,
    )
    run(program, *create, cwd=work, env=env)
    # Only the cache of packages has their licences.
    texts = list((work / "mamba").rglob(f"{WINDOWS_RUNTIME}/info/licenses"))
    if not texts:
        raise ValueError("no licences of the libraries of the Windows compiler")
    for text in texts:
        shutil.copytree(text, tools / "runtime-licenses" / text.parents[1].name)
    shutil.rmtree(work / "mamba")
    shutil.copyfile(lock, made_from)
    return tools


def prepare_source(work: Path, tools: Path) -> Path:
    archive = SOURCE.get(work / f"mkxp-z-{COMMIT}.tar.gz")
    source = work / "source"
    if source.exists():
        shutil.rmtree(source)
    with tarfile.open(archive) as packed:
        packed.extractall(work, filter="data")
    (work / f"mkxp-z-{COMMIT}").rename(source)
    options = ("--strip=1", "--fuzz=0", "--input", RECIPE / SOURCE_PATCH)
    run(tools / "bin/patch", *options, cwd=source, env=dict(os.environ))
    # What the program says of itself.
    (source / "git-hash").write_text(f"{COMMIT}\n", encoding="utf-8")
    libraries = source / "subprojects"
    replace_in(
        libraries / f"{GIT_LIBRARY}.wrap",
        f"revision = {GIT_TAG}\n",
        f"revision = {GIT_COMMIT}\n",
    )
    shutil.copyfile(RECIPE / LIBRARY_PATCH, libraries / "packagefiles" / LIBRARY_PATCH)
    replace_in(
        libraries / f"{PATCHED_LIBRARY}.wrap",
        LAST_PATCH,
        f"    {LIBRARY_PATCH},\n{LAST_PATCH}",
    )
    return source


def replace_in(file: Path, old: str, new: str) -> None:
    text = file.read_text(encoding="utf-8")
    if text.count(old) != 1:
        raise ValueError(f"{file} does not have {old!r} once")
    file.write_text(text.replace(old, new), encoding="utf-8")


def fetch_libraries(source: Path, kept: Path) -> None:
    """Downloads what the source names for its libraries. Meson takes it from there, and checks it again.

    Why not Meson: it waits for a server without an end, and takes one file after the other.
    """
    kept.mkdir(exist_ok=True)
    with ThreadPoolExecutor(DOWNLOADS_AT_ONCE) as pool:
        waiting = [
            pool.submit(download.get, kept / name)
            for wrap in sorted((source / "subprojects").glob("*.wrap"))
            if wrap.stem not in UNUSED
            for name, download in downloads_of(wrap)
        ]
        for download in waiting:
            download.result()


def downloads_of(wrap: Path) -> Iterator[tuple[str, Download]]:
    content = configparser.ConfigParser(interpolation=None)
    content.read(wrap, encoding="utf-8")
    if "wrap-file" not in content:
        return
    named = content["wrap-file"]
    for kind in ("source", "patch"):
        if url := named.get(f"{kind}_url"):
            # The address of GNU leads to one of many servers, and not all of them answer.
            fallback = named.get(f"{kind}_fallback_url") or (
                url.replace("ftpmirror.gnu.org/", "ftp.gnu.org/gnu/")
                if "ftpmirror.gnu.org" in url
                else None
            )
            yield (
                named[f"{kind}_filename"],
                Download(url, named[f"{kind}_hash"], fallback),
            )


def machine_file(target: Target, folder: Path) -> Path:
    """What Meson has to know of the compilers of a target."""

    def tool(name: str, *more: str) -> str:
        return repr([f"{target.prefix}-{name}", *more])

    lines = [
        "[binaries]",
        f"c = {tool('gcc', *target.compile)}",
        f"cpp = {tool('g++', *target.compile)}",
        f"ar = {tool('gcc-ar')}",
        f"strip = {tool('strip')}",
        "cmake = 'cmake'",
    ]
    if target.is_windows:
        lines.append(f"windres = {tool('windres', *target.compile)}")
    lines += [
        "[built-in options]",
        # Why not `-static` for Windows: the source then gets the C++ library as a file of its own.
        "c_link_args = ['-static-libgcc']",
        "cpp_link_args = ['-static-libgcc', '-static-libstdc++']",
    ]
    if target.is_windows:
        lines += [
            # One library has a command that would run its own program. The build does not need it.
            "[properties]",
            "cmake_use_exe_wrapper = false",
            "[host_machine]",
            "system = 'windows'",
            "cpu_family = 'x86_64'",
            "cpu = 'x86_64'",
            "endian = 'little'",
        ]
    file = folder / f"{target.system}.ini"
    file.write_text("\n".join(lines) + "\n", encoding="utf-8")
    return file


def build(
    source: Path, tools: Path, target: Target, own: Path, kept: Path, jobs: int
) -> Path:
    """Builds and installs it, and gives the folder where it is."""
    # Why a PATH of its own: Meson and Ruby take whatever they find there.
    env = {
        "PATH": f"{tools / 'bin'}:/usr/bin:/bin",
        "HOME": str(own),
        "LANG": "C.UTF-8",
        "MESON_PACKAGE_CACHE_DIR": str(kept),
        # Why: programs that are built with a time in them would differ each day.
        "SOURCE_DATE_EPOCH": "315532800",
    }
    target_file = machine_file(target, own)
    if target.is_windows:
        # Ruby would ask `objdump`, which the source keeps from it, and then take the older C library for granted.
        env["rb_cv_msvcrt"] = "ucrt"
        native = machine_file(TARGETS["linux-x86_64"], own)
        machine = ("--cross-file", target_file, "--native-file", native)
    else:
        machine = ("--native-file", target_file)
    built, installed = own / "build", own / "installed"
    for folder in (built, installed):
        if folder.exists():
            shutil.rmtree(folder)
    options = [f"-D{name}={value}" for name, value in OPTIONS.items()]
    setup = ("meson", "setup", "--prefix", installed, *machine, *options, built)
    run(*setup, cwd=source, env=env)
    run("ninja", "-C", built, "-j", str(jobs), cwd=source, env=env)
    install = ("meson", "install", "-C", built, "--no-rebuild", "--tags", "mkxp-z")
    run(*install, cwd=source, env=env)
    return installed


def check_libraries(program: Path, tools: Path, target: Target) -> None:
    """Fails when the program loads something that a system may not have."""
    dump = tools / "bin" / f"{target.prefix}-objdump"
    said = subprocess.run(
        [dump, "-p", program], check=True, capture_output=True, text=True
    ).stdout
    mark = "DLL Name:" if target.is_windows else "NEEDED"
    needed = {
        line.split()[-1] for line in said.splitlines() if line.strip().startswith(mark)
    }
    LOGGER.info("%s loads %s", program.name, ", ".join(sorted(needed)))
    if target.is_windows:
        missing = {name for name in needed if name.startswith(COMPILER_LIBRARIES)}
    else:
        missing = needed - target.system_libraries
    if missing or not needed:
        raise ValueError(f"{program.name} needs {sorted(missing)}")


def used_projects(source: Path, built: Path) -> dict[str, Path]:
    """The libraries that this build has taken, and their folders."""
    said = json.loads(
        (built / "meson-info/intro-projectinfo.json").read_text(encoding="utf-8")
    )
    taken = {project["name"] for project in said["subprojects"]}
    wraps = sorted((source / "subprojects").glob("*.wrap"))
    return {wrap.stem: folder_of(wrap) for wrap in wraps if wrap.stem in taken}


def folder_of(wrap: Path) -> Path:
    for line in wrap.read_text(encoding="utf-8").splitlines():
        key, _, value = line.partition("=")
        if key.strip() == "directory":
            return wrap.parent / value.strip()
    return wrap.with_suffix("")


LICENCE_NAMES = ("licen", "copying", "copyright", "bsdl", "legal")


def licence_texts(folder: Path) -> Iterator[Path]:
    """The files directly in it that are named like a licence, and those of a folder with such a name."""
    for entry in sorted(folder.iterdir()):
        if not entry.name.lower().startswith(LICENCE_NAMES):
            continue
        if entry.is_dir():
            yield from (file for file in sorted(entry.iterdir()) if file.is_file())
        elif entry.is_file():
            yield entry


def licences(projects: dict[str, Path]) -> dict[str, bytes]:
    files = {}
    for name, project in projects.items():
        more = (project / text for text in MORE_LICENCES.get(name, ()))
        texts = [*licence_texts(project), *more]
        if not texts:
            raise ValueError(f"{project.name} has no licence that is known here")
        for text in texts:
            place = text.relative_to(project).as_posix()
            files[f"licenses/{project.name}/{place}"] = text.read_bytes()
    return files


def runtime_licences(tools: Path) -> dict[str, bytes]:
    folder = tools / "runtime-licenses"
    return {
        f"licenses/{file.relative_to(folder).as_posix()}": file.read_bytes()
        for file in folder.rglob("*")
        if file.is_file()
    }


def built_from(name: str, projects: dict[str, Path]) -> bytes:
    lines = [
        f"mkxp-z {VERSION} for {name}, without OpenSSL.",
        "",
        f"Source: {SOURCE.url}",
        f"SHA-256: {SOURCE.sha256}",
        "It names the source of each of these libraries, with its checksum or commit, in `subprojects`:",
        *(f"  {project.name}" for project in projects.values()),
        "",
        "What was changed in mkxp-z:",
        "",
        (RECIPE / SOURCE_PATCH).read_text(encoding="utf-8"),
        f"What was changed in {projects[PATCHED_LIBRARY].name}:",
        "",
        (RECIPE / LIBRARY_PATCH).read_text(encoding="utf-8"),
    ]
    return "\n".join(lines).encode()


def pack(files: dict[str, bytes], programs: set[str], target: Path) -> None:
    target.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(target, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as archive:
        for name, content in sorted(files.items()):
            entry = zipfile.ZipInfo(name, ARCHIVE_TIME)
            entry.create_system = UNIX
            entry.external_attr = (
                PROGRAM_MODE if name in programs else FILE_MODE
            ) << 16
            entry.compress_type = zipfile.ZIP_DEFLATED
            archive.writestr(entry, content)
    digest = hashlib.sha256(target.read_bytes()).hexdigest()
    LOGGER.info("%s: %d bytes, SHA-256 %s", target, target.stat().st_size, digest)


def parse_arguments() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--target", choices=TARGETS, required=True)
    parser.add_argument("--work", type=Path, required=True, help="kept between runs")
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--jobs", type=int, default=os.cpu_count())
    return parser.parse_args()


def main() -> None:
    logging.basicConfig(level=logging.INFO, format="%(asctime)s %(message)s")
    arguments = parse_arguments()
    target = TARGETS[arguments.target]
    work = arguments.work.absolute()
    # A folder for each target, so that one does not spoil the other.
    own = work / arguments.target
    own.mkdir(parents=True, exist_ok=True)

    tools = prepare_tools(work)
    source = prepare_source(own, tools)
    kept = work / "libraries"
    fetch_libraries(source, kept)
    installed = build(source, tools, target, own, kept, arguments.jobs)
    program = "mkxp-z.x86_64" + (".exe" if target.is_windows else "")
    check_libraries(installed / program, tools, target)
    projects = used_projects(source, own / "build")
    files = {
        file.relative_to(installed).as_posix(): file.read_bytes()
        for file in installed.rglob("*")
        if file.is_file()
    }
    # Its settings come from the app.
    del files["mkxp.json"]
    files |= licences(projects)
    if target.is_windows:
        files |= runtime_licences(tools)
    files["BUILT-FROM.txt"] = built_from(arguments.target, projects)
    pack(
        files, {program}, arguments.output / f"mkxp-z-{VERSION}-{arguments.target}.zip"
    )


if __name__ == "__main__":
    main()
