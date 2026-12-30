#!/usr/bin/env python3
# /// script
# requires-python = ">=3.12"
# dependencies = ["cmake==4.5.2", "ninja==1.13.2"]
# ///
"""Build the libretro core of EasyRPG for Android and Linux from its published source.

The source is used only when its checksum is right, and `saves.patch` is applied to it. Its libraries come from one
commit of vcpkg, which names the source of each one with its checksum. The result is one archive for each target
with the core, its licence, the patch and what it was built from.

Needs Git, for Android the NDK (`ANDROID_NDK_ROOT`), and what vcpkg asks for: a C++ compiler, curl, zip, unzip,
tar and pkg-config. It runs on Linux: on Windows, Meson takes the paths of Android for relative ones. The core for
Linux needs a glibc as new as the one of the system that builds it.

Example: uv run easyrpg/build.py --target android-arm64-v8a --work build/easyrpg-core
             --output build/distributions
"""

from __future__ import annotations

import argparse
import hashlib
import logging
import os
import re
import shutil
import subprocess
import tarfile
import urllib.request
import zipfile
from dataclasses import dataclass
from pathlib import Path

LOGGER = logging.getLogger("build_easyrpg_core")

RECIPE = Path(__file__).resolve().parent
VERSION = "0.8.2"
VCPKG_URL = "https://github.com/microsoft/vcpkg"
VCPKG_COMMIT = "9607d1f30f8a2194b6c34a076936748ed03e3d81"
# For the tools that run while it is built. Why: the usual ones are built a second time for debugging.
HOST_TRIPLET = "x64-linux-release"
DOWNLOAD_TIMEOUT_SECONDS = 120
# The core needs nothing but these, which every Android has.
ANDROID_LIBRARIES = {
    "libandroid.so",
    "libc.so",
    "libdl.so",
    "liblog.so",
    "libm.so",
    "libz.so",
}
# The parts of glibc.
LINUX_LIBRARIES = {
    "ld-linux-x86-64.so.2",
    "libc.so.6",
    "libm.so.6",
}
# Why: ZIP has no time before this one, and the same source shall give the same archive.
ARCHIVE_TIME = (1980, 1, 1, 0, 0, 0)


@dataclass(frozen=True)
class Target:
    # The one of `triplets/` for vcpkg.
    triplet: str
    # What the system has. Everything else is in the core.
    libraries: set[str]
    # The name of the processor for Android; none for Linux.
    abi: str | None = None

    def options(self) -> dict[str, str | Path]:
        """What CMake is told for this target alone."""
        if self.abi is None:
            return {"CMAKE_SHARED_LINKER_FLAGS": "-static-libstdc++ -static-libgcc"}
        return {
            "VCPKG_CHAINLOAD_TOOLCHAIN_FILE": ndk()
            / "build/cmake/android.toolchain.cmake",
            "ANDROID_ABI": self.abi,
            "ANDROID_PLATFORM": "android-26",
            "ANDROID_STL": "c++_static",
        }

    def tool(self, name: str) -> str | Path:
        if self.abi is None:
            return name
        tools = next((ndk() / "toolchains/llvm/prebuilt").iterdir()) / "bin"
        return tools / f"llvm-{name}"


TARGETS = {
    "android-arm64-v8a": Target("core-arm64", ANDROID_LIBRARIES, "arm64-v8a"),
    "android-x86_64": Target("core-x64", ANDROID_LIBRARIES, "x86_64"),
    "linux-x86_64": Target("core-linux-x64", LINUX_LIBRARIES),
}


def ndk() -> Path:
    return Path(os.environ["ANDROID_NDK_ROOT"]).absolute()


@dataclass(frozen=True)
class Source:
    # The one in the archive.
    folder: str
    url: str
    sha256: str

    def unpack(self, work: Path) -> Path:
        """Downloads it when it is not there, and always unpacks it anew."""
        archive = work / f"{self.folder}.tar.gz"
        if not archive.exists():
            LOGGER.info("Downloading %s", self.url)
            with urllib.request.urlopen(
                self.url, timeout=DOWNLOAD_TIMEOUT_SECONDS
            ) as response:
                archive.write_bytes(response.read())
        found = hashlib.sha256(archive.read_bytes()).hexdigest()
        if found != self.sha256:
            raise ValueError(f"{archive} has the checksum {found}, not {self.sha256}")
        target = work / self.folder
        if target.exists():
            shutil.rmtree(target)
        with tarfile.open(archive) as packed:
            packed.extractall(work, filter="data")
        return target


PLAYER = Source(
    f"easyrpg-player-{VERSION}",
    f"https://easyrpg.org/downloads/player/{VERSION}/easyrpg-player-{VERSION}.tar.gz",
    "c660216dadf9945d1db1f58cff8b2ec6fa7175af482d3e180feb4c639606cac3",
)
LIBLCF = Source(
    f"liblcf-{VERSION}",
    f"https://easyrpg.org/downloads/player/{VERSION}/liblcf-{VERSION}.tar.gz",
    "d10c6714b632fdf3f7d2db096460e97a54a7d11c2d79f1303c3c6cf884b3ddbd",
)
# The commit that this version of the player names. Its place in the archive of the player is empty.
LIBRETRO_COMMIT = "ae22debd425c33fe355ac2e51d9a140d7e8b3fa6"
LIBRETRO_COMMON = Source(
    f"libretro-common-{LIBRETRO_COMMIT}",
    f"https://github.com/libretro/libretro-common/archive/{LIBRETRO_COMMIT}.tar.gz",
    "fd8775b3aad3d2a00e8ecc073cfc4d82bd43619ce75c639b93f60950fb6c1e36",
)
SOURCES = (PLAYER, LIBLCF, LIBRETRO_COMMON)


def run(*command: str | Path, cwd: Path, env: dict[str, str] | None = None) -> None:
    LOGGER.info("Running %s", " ".join(str(part) for part in command))
    subprocess.run([str(part) for part in command], cwd=cwd, env=env, check=True)


def prepare_vcpkg(folder: Path) -> None:
    if not (folder / ".git").exists():
        folder.mkdir(parents=True, exist_ok=True)
        run("git", "init", "--quiet", cwd=folder)
        run("git", "remote", "add", "origin", VCPKG_URL, cwd=folder)
    fetch = ("git", "fetch", "--quiet", "--depth=1", "origin", VCPKG_COMMIT)
    run(*fetch, cwd=folder)
    run("git", "checkout", "--quiet", "--force", "--detach", VCPKG_COMMIT, cwd=folder)
    # Why: the address in vcpkg asks visitors whether they are a bot. The makers also publish the same version.
    run("git", "apply", RECIPE / "pixman.patch", cwd=folder)
    run(folder / "bootstrap-vcpkg.sh", "-disableMetrics", cwd=folder)


LIBRETRO_PLACE = "builds/libretro/libretro-common"


def prepare_source(work: Path) -> Path:
    source = PLAYER.unpack(work)
    shutil.move(LIBLCF.unpack(work), source / "lib/liblcf")
    (source / LIBRETRO_PLACE).rmdir()
    shutil.move(LIBRETRO_COMMON.unpack(work), source / LIBRETRO_PLACE)
    # Why not `git apply`: inside of another repository it skips what that one does not track.
    run("git", "init", "--quiet", cwd=source)
    run("git", "apply", "--verbose", RECIPE / "saves.patch", cwd=source)
    return source


def build(
    source: Path, vcpkg: Path, target: Target, installed: Path, folder: Path
) -> Path:
    env = os.environ | {"VCPKG_ROOT": str(vcpkg)}
    if target.abi is not None:
        env["ANDROID_NDK_HOME"] = str(ndk())
    options = {
        "CMAKE_BUILD_TYPE": "Release",
        "CMAKE_TOOLCHAIN_FILE": vcpkg / "scripts/buildsystems/vcpkg.cmake",
        "VCPKG_OVERLAY_TRIPLETS": RECIPE / "triplets",
        "VCPKG_TARGET_TRIPLET": target.triplet,
        "VCPKG_HOST_TRIPLET": HOST_TRIPLET,
        "VCPKG_MANIFEST_DIR": RECIPE,
        "VCPKG_INSTALLED_DIR": installed,
        **target.options(),
        "PLAYER_TARGET_PLATFORM": "libretro",
        "PLAYER_BUILD_LIBLCF": "ON",
        "PLAYER_ENABLE_TESTS": "OFF",
        # What is asked for has to be there: a library that is not found would be left out in silence.
        **{f"CMAKE_REQUIRE_FIND_PACKAGE_{name}": "ON" for name in REQUIRED},
        **{f"PLAYER_WITH_{name}": "OFF" for name in LEFT_OUT},
    }
    settings = [
        f"-D{name}={value.as_posix() if isinstance(value, Path) else value}"
        for name, value in options.items()
    ]
    run(
        "cmake",
        "-S",
        source,
        "-B",
        folder,
        "-G",
        "Ninja",
        *settings,
        cwd=source,
        env=env,
    )
    run("cmake", "--build", folder, "--target", "easyrpg_libretro", cwd=source, env=env)
    cores = list(folder.rglob("easyrpg_libretro*.so"))
    if len(cores) != 1:
        raise FileNotFoundError(f"one core was expected, not {cores}")
    return cores[0]


REQUIRED = (
    "freetype",
    "harfbuzz",
    "mpg123",
    "nlohmann_json",
    "OpusFile",
    "SndFile",
    "speexdsp",
    "Vorbis",
    "XMP",
)
LEFT_OUT = ("FLUIDLITE", "FLUIDSYNTH", "LHASA", "WILDMIDI")


def finish(core: Path, target: Target) -> Path:
    """Strips the core, and checks that the system can load it without anything else."""
    stripped = core.with_name("stripped.so")
    run(
        target.tool("strip"),
        "--strip-unneeded",
        "-o",
        stripped,
        core,
        cwd=core.parent,
    )
    said = subprocess.run(
        [target.tool("readelf"), "--dynamic", "--wide", stripped],
        check=True,
        capture_output=True,
        text=True,
        env=os.environ | {"LC_ALL": "C"},
    )
    needed = set(re.findall(r"\(NEEDED\).*\[(.+)\]", said.stdout))
    if not needed:
        raise ValueError(f"no library is named in: {said.stdout}")
    if missing := needed - target.libraries:
        raise ValueError(
            f"the core needs {sorted(missing)}, which the system may not have"
        )
    return stripped


def first_comment(file: Path) -> bytes:
    """Where a file of C has its licence."""
    text = file.read_bytes()
    return text[text.index(b"/*") : text.index(b"*/") + 2] + b"\n"


def licences(source: Path, installed: Path, target: Target) -> dict[str, bytes]:
    """The licences of the engine and of every library in it."""
    texts = {
        "LICENSE.txt": (source / "COPYING").read_bytes(),
        "licenses/liblcf.txt": (source / "lib/liblcf/COPYING").read_bytes(),
        "licenses/libretro-common.txt": first_comment(
            source / LIBRETRO_PLACE / "rthreads/rthreads.c"
        ),
    }
    for text in sorted((installed / target.triplet / "share").glob("*/copyright")):
        texts[f"licenses/{text.parent.name}.txt"] = text.read_bytes()
    return texts


def built_from() -> bytes:
    lines = [
        f"EasyRPG Player {VERSION} as a core of libretro.",
        "",
        *(f"Source: {source.url}\nSHA-256: {source.sha256}" for source in SOURCES),
        "Changed by the file saves.patch beside this one.",
        f"Libraries: {VCPKG_URL}/tree/{VCPKG_COMMIT}",
        "",
    ]
    return "\n".join(lines).encode()


def pack(files: dict[str, bytes], target: Path) -> None:
    target.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(target, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as archive:
        for name, content in files.items():
            entry = zipfile.ZipInfo(name, ARCHIVE_TIME)
            entry.compress_type = zipfile.ZIP_DEFLATED
            archive.writestr(entry, content)
    digest = hashlib.sha256(target.read_bytes()).hexdigest()
    LOGGER.info("%s: %d bytes, SHA-256 %s", target, target.stat().st_size, digest)


def parse_arguments() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--target", choices=TARGETS, required=True)
    parser.add_argument("--work", type=Path, required=True, help="kept between runs")
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--vcpkg", type=Path, help="default: a folder in --work")
    return parser.parse_args()


def main() -> None:
    logging.basicConfig(level=logging.INFO, format="%(asctime)s %(message)s")
    arguments = parse_arguments()
    work = arguments.work.absolute()
    work.mkdir(parents=True, exist_ok=True)
    vcpkg = (arguments.vcpkg or work / "vcpkg").absolute()
    target = TARGETS[arguments.target]
    # A folder for each target, so that all can be built at the same time.
    own = work / arguments.target
    own.mkdir(exist_ok=True)

    prepare_vcpkg(vcpkg)
    source = prepare_source(own)
    installed = own / "installed"
    core = build(source, vcpkg, target, installed, own / "build")
    files = {
        "easyrpg_libretro.so": finish(core, target).read_bytes(),
        "BUILT-FROM.txt": built_from(),
        "saves.patch": (RECIPE / "saves.patch").read_bytes(),
        **licences(source, installed, target),
    }
    pack(files, arguments.output / f"easyrpg-core-{VERSION}-{arguments.target}.zip")


if __name__ == "__main__":
    main()
