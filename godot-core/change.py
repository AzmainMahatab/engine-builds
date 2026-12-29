"""Adds the platform "libretro" to a source tree of Godot 4: change.py <folder of Godot>.

Godot takes a new platform as a folder. Only one of its own files names the platforms: the one that decides who gets
the functions of OpenGL looked up while the program runs.
"""

import shutil
import sys
from pathlib import Path


def replace(file: Path, old: str, new: str) -> None:
    text = file.read_text(encoding="utf-8")
    if text.count(old) != 1:
        sys.exit(f"{file}: expected once, found {text.count(old)} times: {old}")
    file.write_text(text.replace(old, new), encoding="utf-8", newline="\n")


def main() -> None:
    godot = Path(sys.argv[1])
    shutil.copytree(Path(__file__).parent / "libretro", godot / "platform" / "libretro")
    lookup = godot / "drivers" / "gl_context" / "SCsub"
    replace(lookup, '["macos", "windows", "linuxbsd"]', '["macos", "windows", "linuxbsd", "libretro"]')
    replace(lookup, 'env["platform"] == "linuxbsd"', 'env["platform"] in ["linuxbsd", "libretro"]')


if __name__ == "__main__":
    main()
