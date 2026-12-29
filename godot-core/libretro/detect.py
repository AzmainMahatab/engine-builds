"""Godot as a core of libretro for Android: one library that a front end loads, without Java and without a window."""

import os
import sys
from typing import TYPE_CHECKING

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


def has_window_of_its_own() -> bool:
    return os.path.exists("drivers/vulkan/rendering_context_driver_vulkan.h")


def get_flags() -> list:
    flags = {
        # Why not in 4.2: it asks Vulkan for a window in another way, which this platform has no answer to.
        "vulkan": has_window_of_its_own(),
        "arch": "arm64",
        "target": "template_release",
        "opengl3": True,
        "accesskit": False,
        "sdl": False,
        # A game lies outside of the program.
        "disable_path_overrides": False,
        "supported": [],
    }
    # Every version takes pairs, and the older ones nothing else.
    return list(flags.items())


def configure(env: "SConsEnvironment") -> None:
    if env["arch"] not in TRIPLES:
        sys.exit(f"{get_name()} is built for {' and '.join(TRIPLES)}, not for {env['arch']}")
    tools = os.path.join(os.environ["ANDROID_NDK_HOME"], "toolchains/llvm/prebuilt/linux-x86_64/bin")
    if not os.path.isdir(tools):
        sys.exit(f"There is no NDK for Linux in {tools}")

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
    if env["vulkan"]:
        env.AppendUnique(CPPDEFINES=["VULKAN_ENABLED", "RD_ENABLED"])
    env.Append(LIBS=["log", "dl", "m"])
