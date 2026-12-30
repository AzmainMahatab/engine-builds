# engine-builds

Builds of open-source game engines from their public sources, for systems that the projects offer no build of
their own for. The workflow "Engines" is started by hand and makes one of them.

| What | Version | Licence | Systems | How |
|---|---|---|---|---|
| [mGBA](https://github.com/mgba-emu/mgba), as a libretro core | 0.11.0 | MPL-2.0 | Linux and Windows x86_64, Android arm64-v8a and x86_64 | the workflow itself |
| [gpSP](https://github.com/libretro/gpsp), as a libretro core | commit of 2026-12-27 | GPL-2.0 | the same | the workflow itself |
| [VBA-M](https://github.com/visualboyadvance-m/visualboyadvance-m), as a libretro core | 2.2.3 | GPL-2.0 | the same | the workflow itself, with `vbam/save-type.patch` |
| [EasyRPG Player](https://github.com/EasyRPG/Player), as a libretro core | 0.8.2 | GPL-3.0-or-later | Android arm64-v8a and x86_64, Linux x86_64 | `easyrpg/` |
| [mkxp-z](https://github.com/mkxp-z/mkxp-z) | one commit | GPL-2.0-or-later | Linux and Windows x86_64 | `mkxp-z/` |
| [mkxp-z as proposed](https://github.com/mkxp-z/mkxp-z/pull/255), as a libretro core | one commit | GPL-3.0-or-later | Android arm64-v8a and x86_64 | the workflow itself |
| [KrKr2](https://github.com/2468785842/krkr2), for games of KiriKiri | 2.0.0-preview.5 | MIT, with parts under other licences | Linux and Windows x86_64 | the workflow itself |
| [KrKr2](https://github.com/2468785842/krkr2), as a libretro core | 2.0.0-preview.5 | MIT, with parts under other licences | Android arm64-v8a and x86_64 | `krkr2-core/`, which is the front around it |
| [ONScripter](https://github.com/iyzsong/onscripter-libretro), as a libretro core | 0.3 | GPL-3.0-or-later, with parts under other licences | Android arm64-v8a and x86_64 | `onscripter/` |
| [Ruffle](https://github.com/ruffle-rs/ruffle), as a libretro core | 0.8.0 | MIT or Apache-2.0 | Android arm64-v8a and x86_64 | `ruffle-core/`, which is the core around it |
| [Godot](https://github.com/godotengine/godot), as a libretro core | 3.5, 3.6 and 4.2 to 4.8 | MIT, with parts under other licences | Android arm64-v8a and x86_64 | `godot-core/`, which is a platform for it. Godot 4 draws with Forward+ and Mobile through Vulkan, or with Compatibility through OpenGL ES, and Godot 3 with GLES3 or GLES2 |
| Libraries of glibc for engines made for desktop Linux | see `glibc/packages.json` | see each archive | Android arm64-v8a and x86_64 | `glibc/` |

Each build is from one exact version, checked by its commit or checksum. The patches used are beside the scripts,
and every archive has its licences and says what it was built from. This repository is not affiliated with these
projects.
