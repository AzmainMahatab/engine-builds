"""Godot as a core of libretro for Android: one library that a front end loads, without Java and without a window."""

import os
import sys
from typing import TYPE_CHECKING

from methods import print_error
from platform_methods import validate_arch

if TYPE_CHECKING:
    from misc.utility.scons_hints import *

# As much as Godot itself asks for on Android.
ANDROID_API = 24

TRIPLES = {"arm64": "aarch64-linux-android", "x86_64": "x86_64-linux-android"}


def get_name() -> str:
    return "Libretro"


def can_build() -> bool:
    return sys.platform.startswith("linux") and "ANDROID_NDK_HOME" in os.environ


def get_opts() -> list:
    return []


def get_flags() -> dict:
    return {
        "arch": "arm64",
        "target": "template_release",
        # The front end gives a context of OpenGL ES, and nothing else to draw with.
        "vulkan": False,
        "opengl3": True,
        "accesskit": False,
        "sdl": False,
        # A game lies outside of the program.
        "disable_path_overrides": False,
        "supported": [],
    }


def configure(env: "SConsEnvironment") -> None:
    validate_arch(env["arch"], get_name(), list(TRIPLES))
    tools = os.path.join(os.environ["ANDROID_NDK_HOME"], "toolchains/llvm/prebuilt/linux-x86_64/bin")
    if not os.path.isdir(tools):
        print_error(f"There is no NDK for Linux in {tools}")
        sys.exit(255)

    env["CC"] = f"{tools}/clang"
    env["CXX"] = f"{tools}/clang++"
    env["AS"] = f"{tools}/clang"
    env["AR"] = f"{tools}/llvm-ar"
    env["RANLIB"] = f"{tools}/llvm-ranlib"
    env["SHLIBSUFFIX"] = ".so"
    if env["lto"] == "auto":
        env["lto"] = "none"

    target = ["-target", f"{TRIPLES[env['arch']]}{ANDROID_API}"]
    env.Append(ASFLAGS=[target, "-c"])
    env.Append(CCFLAGS=target)
    env.Append(LINKFLAGS=target)
    env.Append(CCFLAGS=["-fPIC", "-ffunction-sections", "-funwind-tables", "-fstack-protector-strong"])
    env.Append(CCFLAGS=["-fvisibility=hidden", "-ffp-contract=off"])
    if env["arch"] == "arm64":
        env.Append(CCFLAGS=["-mfix-cortex-a53-835769"])
        env.Append(CPPDEFINES=["__ARM_ARCH_8A__"])

    env.Append(LINKFLAGS=["-Wl,--gc-sections", "-Wl,--no-undefined", "-Wl,--as-needed", "-Wl,-z,max-page-size=16384"])
    env.Append(LINKFLAGS=["-static-libstdc++", "-Wl,-soname,godot_libretro.so"])
    # Why: what the static libraries hold is not for others, and only the core's own functions are looked up.
    env.Append(LINKFLAGS=["-Wl,--exclude-libs,ALL"])

    env.Prepend(CPPPATH=["#platform/libretro"])
    env.Append(CPPDEFINES=["LIBRETRO_ENABLED", "UNIX_ENABLED", "GLES3_ENABLED", ("_FILE_OFFSET_BITS", 64)])
    env.Append(LIBS=["log", "dl", "m"])
