"""Godot 3 as a core of libretro for Android: one library that a front end loads, without Java and without a window."""

import os
import sys

# As the platform for Godot 4.
ANDROID_API = 24

TRIPLES = {"arm64": "aarch64-linux-android", "x86_64": "x86_64-linux-android"}

# As the platform for Android names them, for the modules that ask for its processors.
ANDROID_NAMES = {"arm64": "arm64v8", "x86_64": "x86_64"}


def is_active():
    return True


def get_name():
    return "Libretro"


def can_build():
    return sys.platform.startswith("linux") and "ANDROID_NDK_HOME" in os.environ


def get_opts():
    return []


def get_flags():
    return [("tools", False), ("bits", "64")]


def configure(env):
    if env["arch"] not in TRIPLES:
        sys.exit("%s is built for %s, not for %s" % (get_name(), " and ".join(TRIPLES), env["arch"]))
    if env["target"] != "release" or env["tools"]:
        sys.exit("%s is built with target=release tools=no" % get_name())
    tools = os.path.join(os.environ["ANDROID_NDK_HOME"], "toolchains/llvm/prebuilt/linux-x86_64/bin")
    if not os.path.isdir(tools):
        sys.exit("There is no NDK for Linux in %s" % tools)

    env["android_arch"] = ANDROID_NAMES[env["arch"]]
    env["CC"] = tools + "/clang"
    env["CXX"] = tools + "/clang++"
    env["AS"] = tools + "/clang"
    env["AR"] = tools + "/llvm-ar"
    env["RANLIB"] = tools + "/llvm-ranlib"
    env["SHLIBSUFFIX"] = ".so"
    if "lto" in env:
        env["lto"] = "none"

    target = ["-target", TRIPLES[env["arch"]] + str(ANDROID_API)]
    env.Append(ASFLAGS=[target, "-c"])
    env.Append(CCFLAGS=target)
    env.Append(LINKFLAGS=target)
    env.Append(CCFLAGS=["-O3", "-fPIC", "-ffunction-sections", "-funwind-tables", "-fstack-protector-strong"])
    # Why without strict aliasing: as Godot 3 itself is built for Android.
    env.Append(CCFLAGS=["-fvisibility=hidden", "-fno-strict-aliasing", "-ffp-contract=off"])
    if env["arch"] == "arm64":
        env.Append(CCFLAGS=["-mfix-cortex-a53-835769"])
        env.Append(CPPDEFINES=["__ARM_ARCH_8A__"])
    # Without the editor nothing needs them.
    env.Append(CXXFLAGS=["-fno-rtti"])
    env.Append(CPPDEFINES=["NO_SAFE_CAST"])

    env.Append(LINKFLAGS=["-Wl,--gc-sections", "-Wl,--no-undefined", "-Wl,--as-needed", "-Wl,-z,max-page-size=16384"])
    env.Append(LINKFLAGS=["-static-libstdc++", "-Wl,-soname,godot_libretro.so"])
    # Why: what the static libraries hold is not for others, and only the core's own functions are looked up.
    env.Append(LINKFLAGS=["-Wl,--exclude-libs,ALL"])

    env.Prepend(CPPPATH=["#platform/libretro"])
    env.Append(CPPDEFINES=["LIBRETRO_ENABLED", "UNIX_ENABLED", "GLES_ENABLED", ("_FILE_OFFSET_BITS", 64)])
    env.Append(LIBS=["EGL", "GLESv3", "GLESv2", "log", "z", "dl", "m"])
