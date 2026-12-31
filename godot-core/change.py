"""Adds the platform "libretro" to a source tree of Godot 3.5, 3.6 or 4.2 to 4.8: change.py <folder of Godot>.

Godot takes a new platform as a folder. Two of its own files name the platforms that they do something for: the one that
has the functions of OpenGL looked up while the program runs, and the one that adds the part of zstd in assembly.

How to find the fonts of Android is taken from Godot's own platform for Android, whose class needs Java for the rest.
Godot 3 knows no fonts of the system.
"""

import re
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


def replace_each(file: Path, pattern: str, new: str, count: int) -> None:
    text, found = re.subn(pattern, new, file.read_text(encoding="utf-8"))
    if found != count:
        sys.exit(f"{file}: expected this {count} times, found {found}: {pattern!r}")
    file.write_text(text, encoding="utf-8", newline="\n")


def share_stores(godot: Path) -> None:
    """Has shapes in 2D lie one after the other in one buffer, see libretro3/shape_store.h."""
    of_a_corner = (
        "(sizeof(Vector2) + (p_colors && !p_singlecolor ? sizeof(Color) : 0) + (p_uvs ? sizeof(Vector2) : 0)"
    )
    bones = " + (p_bones && p_weights ? 4 * (sizeof(int) + sizeof(float)) : 0)"
    upload = r"storage->buffer_orphan_and_upload\(data\.polygon_{}size, (?:0|buffer_ofs), (.+?), (&?\w+(?:\[0\])?), GL_{}ARRAY_BUFFER, .+\);"
    for renderer, index_uploads in (("gles2", 4), ("gles3", 2)):
        header = godot / "drivers" / renderer / f"rasterizer_canvas_base_{renderer}.h"
        source = header.with_suffix(".cpp")
        replace_once(
            header,
            "\t\tuint32_t polygon_index_buffer_size;\n",
            "\t\tuint32_t polygon_index_buffer_size;\n"
            "\t\tShapeStore corners{ GL_ARRAY_BUFFER };\n"
            "\t\tShapeStore corner_indices{ GL_ELEMENT_ARRAY_BUFFER };\n",
        )
        replace_once(
            header,
            f'#include "rasterizer_storage_{renderer}.h"\n',
            f'#include "platform/libretro/shape_store.h"\n#include "rasterizer_storage_{renderer}.h"\n',
        )
        # The corners of a shape, then what else each of them has.
        corners = upload.format("buffer_", "").replace("(&?\\w+(?:\\[0\\])?)", "p_vertices")
        replace_each(
            source,
            corners,
            f"data.corners.open(p_vertex_count * {of_a_corner}));\n\tbuffer_ofs = data.corners.add(p_vertices, \\1);",
            3,
        )
        text = source.read_text(encoding="utf-8")
        start = text.index("::_draw_polygon(")
        text = text[:start] + text[start:].replace(f"{of_a_corner})", f"{of_a_corner}{bones})", 1)
        source.write_text(text, encoding="utf-8", newline="\n")
        replace_each(
            source,
            r"RAST_FAIL_COND\(!storage->safe_buffer_sub_data\(data\.polygon_buffer_size, GL_ARRAY_BUFFER, buffer_ofs, (.+), (\w+), buffer_ofs_after\)\);",
            r"buffer_ofs = data.corners.add(\2, \1);",
            8,
        )
        replace_each(source, r"\t+buffer_ofs = buffer_ofs_after;\n", "", 11)
        if renderer == "gles2":
            replace_each(
                source,
                r"(VS::ARRAY_VERTEX, 2, GL_FLOAT, GL_FALSE, sizeof\(Vector2\)), nullptr",
                r"\1, CAST_INT_TO_UCHAR_PTR(buffer_ofs)",
                3,
            )
        # What the corners are drawn in.
        replace_each(
            source,
            upload.format("index_buffer_", "ELEMENT_"),
            r"data.corners.close();\n\tconst uint32_t index_ofs = data.corner_indices.put(\2, \1);",
            index_uploads,
        )
        replace_each(
            source,
            r"(glDrawElements\(\w+, p_index_count, GL_UNSIGNED_\w+), nullptr",
            r"\1, CAST_INT_TO_UCHAR_PTR(index_ofs)",
            index_uploads,
        )
        replace_once(
            source,
            "\tglDrawArrays(p_primitive, 0, p_vertex_count);",
            "\tdata.corners.close();\n\tglDrawArrays(p_primitive, 0, p_vertex_count);",
        )
        # A shape of up to four corners. How they lie is told once, from the start of the buffer.
        replace_each(
            source,
            upload.format("buffer_", ""),
            r"const uint32_t corner_size = stride * sizeof(float);\n"
            r"\tconst int first = data.corners.put(\2, \1, corner_size) / corner_size;",
            1,
        )
        replace_once(source, "glDrawArrays(prim[p_points], 0, p_points);", "glDrawArrays(prim[p_points], first, p_points);")


def share_batches(godot: Path) -> None:
    """Has the joined pictures in 2D lie one after the other in one buffer too. Godot takes a new one for each batch."""
    for renderer in ("gles2", "gles3"):
        header = godot / "drivers" / renderer / f"rasterizer_canvas_{renderer}.h"
        source = header.with_suffix(".cpp")
        replace_once(
            header,
            "\t// low level batch funcs\n",
            # Why this much: as many of the smallest corners as those numbers reach. What lies behind them is never used.
            "\tShapeStore batches{ GL_ARRAY_BUFFER, 256 * 1024 };\n"
            "\t// Where in that buffer the current batches begin, in corners.\n"
            "\tuint32_t batches_first = 0;\n"
            "\tvoid _put_batches(const void *p_corners, uint32_t p_corner_size, uint32_t p_count);\n\n"
            "\t// low level batch funcs\n",
        )
        replace_once(
            source,
            "\t// orphan the old (for now)\n\tif (bdata.buffer_mode_batch_upload_send_null) {\n"
            "\t\tglBufferData(GL_ARRAY_BUFFER, 0, nullptr, buffer_usage_flag); // GL_DYNAMIC_DRAW);\n\t}\n\n",
            "",
        )
        replace_each(source, r"\t// usage flag is a project setting\n\tGLenum [^}]+\}\n\n", "", 1)
        replace_each(
            source,
            r"glBufferData\(GL_ARRAY_BUFFER, sizeof\((Batch\w+)\) \* ([\w.]+)\.size\(\), (.+), buffer_usage_flag\);",
            r"_put_batches(\3, sizeof(\1), \2.size());",
            5,
        )
        name = renderer.upper()
        # Why four: the corners of a picture are named by numbers that are made once, four for each. Those reach no further
        # than the longest batch, so the next ones begin at the start again when they would go beyond.
        replace_once(
            source,
            f"void RasterizerCanvas{name}::_batch_upload_buffers() {{\n",
            f"void RasterizerCanvas{name}::_put_batches(const void *p_corners, uint32_t p_corner_size, uint32_t p_count) {{\n"
            "\tconst uint32_t end = bdata.vertex_buffer_size_units * p_corner_size;\n"
            "\tbatches_first = batches.put(p_corners, p_count * p_corner_size, 4 * p_corner_size, end) / p_corner_size;\n"
            "}\n\n"
            f"void RasterizerCanvas{name}::_batch_upload_buffers() {{\n",
        )
        replace_each(source, r"int64_t offset = p_batch\.first_vert( \* 3)?;", r"int64_t offset = (batches_first + p_batch.first_vert)\1;", 3)
    # What all of a layer has in common, which is the same for every layer of a picture and was sent when that began.
    replace_once(
        godot / "drivers" / "gles3" / "rasterizer_canvas_gles3.cpp",
        "\tglBindBuffer(GL_UNIFORM_BUFFER, state.canvas_item_ubo);\n"
        "\tglBufferData(GL_UNIFORM_BUFFER, sizeof(CanvasItemUBO), &state.canvas_item_ubo_data, _buffer_upload_usage_flag);\n"
        "\tglBindBuffer(GL_UNIFORM_BUFFER, 0);\n\n",
        "",
    )


def change_three(godot: Path) -> None:
    # Every platform has one, for the editor.
    shutil.copy(godot / "platform" / "x11" / "logo.png", godot / "platform" / "libretro")
    draw_as_on_android(godot)
    share_stores(godot)
    share_batches(godot)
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
