"""Adds the platform "libretro" to a source tree of Godot 3.5, 3.6 or 4.2 to 4.8: change.py <folder of Godot>.

Godot takes a new platform as a folder. Two of its own files name the platforms that they do something for: the one that
has the functions of OpenGL looked up while the program runs, and the one that adds the part of zstd in assembly.

How to find the fonts of Android is taken from Godot's own platform for Android, whose class needs Java for the rest.
Godot 3 knows no fonts of the system.
"""

import shutil
import sys
from pathlib import Path

FONTS_HEADER = """#pragma once

#include "core/string/ustring.h"
#include "core/templates/hash_map.h"
#include "core/templates/hash_set.h"
#include "core/templates/list.h"
#include "core/templates/vector.h"

// The fonts of Android, found as platform/android/os_android.cpp does it.
class SystemFonts {
@STATE@
	void _load_system_font_config()@CONST@;

public:
	Vector<String> get_system_fonts() const;
	String get_system_font_path(const String &p_font_name, int p_weight, int p_stretch, bool p_italic) const;
	Vector<String> get_system_font_path_for_text(const String &p_font_name, const String &p_text, const String &p_locale, const String &p_script, int p_weight, int p_stretch, bool p_italic) const;
};
"""

FONTS_SOURCE = """#include "system_fonts.h"

#include "core/io/dir_access.h"
#include "core/io/xml_parser.h"

@FUNCTIONS@"""


def add_platform(file: Path, *lists: str) -> None:
    """Names the platform beside "linuxbsd" in the one of these lists that the file has."""
    text = file.read_text(encoding="utf-8")
    found = [known for known in lists if known in text]
    if len(found) != 1 or text.count(found[0]) != 1:
        sys.exit(f"{file}: expected one of these once: {lists}")
    file.write_text(
        text.replace(found[0], found[0].replace('"linuxbsd"', '"libretro", "linuxbsd"')), encoding="utf-8", newline="\n"
    )


def between(file: Path, start: str, end: str) -> str:
    text = file.read_text(encoding="utf-8")
    if text.count(start) != 1 or text.count(end) != 1 or text.index(start) > text.index(end):
        sys.exit(f"{file}: expected once and in this order: {start!r}, {end!r}")
    return text[text.index(start) : text.index(end)]


def take_fonts(android: Path, platform: Path) -> None:
    state = between(android / "os_android.h", "\tstruct FontInfo {", "\tGodotJavaWrapper *godot_java")
    functions = between(
        android / "os_android.cpp",
        "void OS_Android::_load_system_font_config()",
        "String OS_Android::get_executable_path() const {",
    )
    functions = functions.replace("OS_Android", "SystemFonts")
    # Why: the program may be started without the variables of Android, and the folder is the same on every device.
    functions = functions.replace('String(getenv("ANDROID_ROOT"))', 'String("/system")')
    if "getenv" in functions:
        sys.exit("os_android.cpp: the fonts depend on something else of the environment")
    is_const = functions.startswith("void SystemFonts::_load_system_font_config() const {")
    header = FONTS_HEADER.replace("@STATE@", state).replace("@CONST@", " const" if is_const else "")
    (platform / "system_fonts.h").write_text(header, encoding="utf-8", newline="\n")
    source = FONTS_SOURCE.replace("@FUNCTIONS@", functions.rstrip() + "\n")
    (platform / "system_fonts.cpp").write_text(source, encoding="utf-8", newline="\n")


def replace_once(file: Path, old: str, new: str) -> None:
    text = file.read_text(encoding="utf-8")
    if text.count(old) != 1:
        sys.exit(f"{file}: expected this once: {old!r}")
    file.write_text(text.replace(old, new), encoding="utf-8", newline="\n")


def draw_as_on_android(godot: Path) -> None:
    """Has the renderers of Godot 3 take the ways that they have for Android, also where the platform is not that one."""
    for renderer in ("gles2", "gles3"):
        folder = godot / "drivers" / renderer
        replace_once(
            folder / "SCsub",
            'env.add_source_files(env.drivers_sources, "*.cpp")',
            'env_android = env.Clone()\nenv_android.Append(CPPDEFINES=["ANDROID_ENABLED"])\n'
            'env_android.add_source_files(env.drivers_sources, "*.cpp")',
        )
        # Why: a chip that has S3TC takes such a picture as it is. Godot's reason against it, a game that was packed for
        # Android without those pictures, does not hold for one that was packed for a computer.
        replace_once(
            folder / f"rasterizer_storage_{renderer}.cpp",
            "#if defined(ANDROID_ENABLED) || defined(IPHONE_ENABLED)\n\tconfig.s3tc_supported = false;",
            "#if defined(IPHONE_ENABLED)\n\tconfig.s3tc_supported = false;",
        )


def replace_all(file: Path, old: str, new: str) -> None:
    text = file.read_text(encoding="utf-8")
    if old not in text:
        sys.exit(f"{file}: expected this: {old!r}")
    file.write_text(text.replace(old, new), encoding="utf-8", newline="\n")


def change_three(godot: Path) -> None:
    # Every platform has one, for the editor.
    shutil.copy(godot / "platform" / "x11" / "logo.png", godot / "platform" / "libretro")
    draw_as_on_android(godot)
    # The decoder of videos has parts for the processors of Android.
    replace_all(
        godot / "modules" / "webm" / "libvpx" / "SCsub",
        'env["platform"] == "android"',
        'env["platform"] in ["android", "libretro"]',
    )
    # What native extensions ask about the Java of an app, which is not there.
    java = godot / "modules" / "gdnative" / "android" / "android_gdn.cpp"
    replace_all(java, "#ifdef __ANDROID__", "#ifdef ANDROID_ENABLED")
    replace_once(
        java,
        "#ifdef ANDROID_ENABLED\n#include \"platform/android/java_godot_wrapper.h\"\n",
        "#include <jni.h>\n#ifdef ANDROID_ENABLED\n#include \"platform/android/java_godot_wrapper.h\"\n",
    )
    replace_once(java, "#else\n#define JNIEnv void\n#define jobject void *\n#endif", "#endif")
    core = godot / "core" / "SCsub"
    if "huf_decompress_amd64.S" in core.read_text(encoding="utf-8"):  # Since 3.6.
        replace_once(
            core,
            '["android", "iphone", "osx", "server", "x11"]',
            '["android", "iphone", "libretro", "osx", "server", "x11"]',
        )


def change_four(godot: Path) -> None:
    platform = godot / "platform" / "libretro"
    take_fonts(godot / "platform" / "android", platform)
    lookup = godot / "drivers" / "gl_context" / "SCsub"
    add_platform(lookup, '["macos", "windows", "linuxbsd"]')
    # Since 4.7 what is for Linux alone is a list of its own.
    if (alone := 'env["platform"] == "linuxbsd"') in (text := lookup.read_text(encoding="utf-8")):
        lookup.write_text(text.replace(alone, 'env["platform"] in ["libretro", "linuxbsd"]'), encoding="utf-8", newline="\n")
    add_platform(
        godot / "core" / "SCsub",
        '["android", "ios", "linuxbsd", "macos", "windows"]',
        '["android", "ios", "linuxbsd", "macos"]',
    )



def main() -> None:
    godot = Path(sys.argv[1])
    here = Path(__file__).parent
    major = "3" if "major = 3\n" in (godot / "version.py").read_text(encoding="utf-8") else "4"
    platform = godot / "platform" / "libretro"
    shutil.copytree(here / f"libretro{major}", platform)
    shutil.copytree(here / "common", platform, dirs_exist_ok=True)
    {"3": change_three, "4": change_four}[major](godot)


if __name__ == "__main__":
    main()
