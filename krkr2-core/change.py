"""Turns the source of KrKr2 into a core of libretro: change.py <folder of the source>.

Every change says how often its text is expected, so a newer version that differs is noticed.
"""

import re
import shutil
import sys
from pathlib import Path

HERE = Path(__file__).parent

HOST = "cpp/core/host/CMakeLists.txt"
MIXER = "cpp/core/sound/backend/WaveMixer.cpp"
PLATFORM = "cpp/core/host/platform/Platform_android.cpp"

LINKED = """find_package(SDL3 3.4.8 EXACT CONFIG REQUIRED)
        target_link_libraries(${PROJECT_NAME} PRIVATE
            SDL3::SDL3 core_host_services core_settings core_input core_launch)
        target_include_directories(${PROJECT_NAME} PRIVATE "${KRKR2_GENERATED_DIR}")
        krkr2_target_include_base_headers(${PROJECT_NAME})
        krkr2_target_include_environ_headers(${PROJECT_NAME})
        # Threads of the engine still run when a front end lets go of the core.
        target_link_options(${PROJECT_NAME} PRIVATE
            -Wl,-z,nodelete -Wl,--exclude-libs,ALL -Wl,-Bsymbolic)
        set_target_properties(${PROJECT_NAME} PROPERTIES PREFIX "" OUTPUT_NAME krkr2_libretro)"""

# (file, text, its replacement, how often it is there)
CHANGES: list[tuple[str, str, str, int]] = [
    (
        "CMakeLists.txt",
        "SHARED platforms/android/cpp/main.cpp",
        "SHARED cpp/core/libretro/Libretro.cpp cpp/core/libretro/Host.cpp",
        1,
    ),
    ("CMakeLists.txt", "add_subdirectory(platforms/android/cpp)", LINKED, 1),
    # The window, the display and the gamepads of the system: Host.cpp takes their place.
    (HOST, "    headless/HeadlessHost.cpp\n", "", 1),
    (HOST, "    sdl3/NativeServices.cpp\n", "", 1),
    (HOST, "    sdl3/SdlHost.cpp\n", "", 1),
    (HOST, "    sdl3/SdlGamepads.cpp\n", "", 1),
    (HOST, "        sdl3/android/NativeHost.cpp\n", "", 1),
    # Without a device for the sound, what is mixed goes to the front end, always in the same format.
    (MIXER, "#if defined(TVP_PLATFORM_ANDROID)", "#if 0", 3),
    (MIXER, '#include "WaveImpl.h"\n', '#include "WaveImpl.h"\n#include "../../libretro/Host.h"\n', 1),
    (MIXER, "    bool specLocked = false;\n", "    bool specLocked = true;\n", 1),
    (
        MIXER,
        "        FillBuffer(scratch.data(), static_cast<int>(bytes));\n    }\n",
        "        FillBuffer(scratch.data(), static_cast<int>(bytes));\n"
        "        krkr::core::TakeSound(scratch.data(), bytes);\n    }\n",
        1,
    ),
    # There is no activity to ask.
    (PLATFORM, '#include "AndroidActivity.h"\n', '#include "../../libretro/Host.h"\n', 1),
    (PLATFORM, "SDL_GetAndroidInternalStoragePath()", "krkr::core::SystemFolder().c_str()", 1),
    (PLATFORM, "SDL_GetAndroidExternalStoragePath()", "static_cast<const char *>(nullptr)", 2),
    # What the front end reads is the error output.
    ("cpp/core/log/TVPInitLog.cpp", "defined(ANDROID)", "defined(KRKR2_LOGCAT)", 5),
]

# (file, a pattern from the head of a function to its end, its replacement)
FUNCTIONS: list[tuple[str, str, str]] = [
    (
        PLATFORM,
        r"std::string TVPGetCurrentLanguage\(\) \{.*?\n\}\n",
        'std::string TVPGetCurrentLanguage() { return "en_us"; }\n',
    ),
    (
        PLATFORM,
        r"void TVPExitApplication\(int code\) \{.*?\n\}\n",
        "void TVPExitApplication(int) {\n"
        "    TVPDeliverCompactEvent(TVP_COMPACT_LEVEL_MAX);\n"
        "    krkr::core::End();\n}\n",
    ),
    (
        PLATFORM,
        r"void TVPSendToOtherApp\(const std::string &filename\) \{.*?\n\}\n",
        "void TVPSendToOtherApp(const std::string &filename) {\n"
        '    G_CoreLog.warn("The game wants to open {}", filename);\n}\n',
    ),
]


def write(path: Path, text: str) -> None:
    path.write_text(text, encoding="utf-8", newline="\n")


def change(source: Path) -> None:
    for name, old, new, expected in CHANGES:
        path = source / name
        text = path.read_text(encoding="utf-8")
        if (found := text.count(old)) != expected:
            sys.exit(f"{name}: {old!r} is there {found} times, not {expected}")
        write(path, text.replace(old, new))
    for name, pattern, new in FUNCTIONS:
        path = source / name
        text, found = re.subn(
            pattern, lambda _, new=new: new, path.read_text(encoding="utf-8"), flags=re.DOTALL
        )
        if found != 1:
            sys.exit(f"{name}: {pattern!r} is there {found} times, not once")
        write(path, text)
    folder = source / "cpp/core/libretro"
    folder.mkdir()
    for name in ("Host.h", "Host.cpp", "Libretro.cpp"):
        shutil.copyfile(HERE / name, folder / name)


if __name__ == "__main__":
    change(Path(sys.argv[1]))
