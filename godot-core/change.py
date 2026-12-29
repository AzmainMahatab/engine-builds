"""Adds the platform "libretro" to a source tree of Godot 4.2 to 4.8: change.py <folder of Godot>.

Godot takes a new platform as a folder. Two of its own files name the platforms that they do something for: the one that
has the functions of OpenGL looked up while the program runs, and the one that adds the part of zstd in assembly.

How to find the fonts of Android is taken from Godot's own platform for Android, whose class needs Java for the rest.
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


def main() -> None:
    godot = Path(sys.argv[1])
    platform = godot / "platform" / "libretro"
    shutil.copytree(Path(__file__).parent / "libretro", platform)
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


if __name__ == "__main__":
    main()
