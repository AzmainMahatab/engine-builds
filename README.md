# engine-builds

Builds of open-source game engines from their public sources, for systems that the projects offer no build of
their own for. The workflow "Engines" is started by hand and makes one of them.

| What | Version | Licence | Systems | How |
|---|---|---|---|---|
| [mGBA](https://github.com/mgba-emu/mgba), as a libretro core | 0.11.0 | MPL-2.0 | Linux and Windows x86_64, Android arm64-v8a and x86_64 | the workflow itself |
| [EasyRPG Player](https://github.com/EasyRPG/Player), as a libretro core | 0.8.2 | GPL-3.0-or-later | Android arm64-v8a and x86_64 | `easyrpg/` |
| [mkxp-z](https://github.com/mkxp-z/mkxp-z) | one commit | GPL-2.0-or-later | Linux and Windows x86_64 | `mkxp-z/` |
| Libraries of glibc for engines made for desktop Linux | see `glibc/packages.json` | see each archive | Android arm64-v8a and x86_64 | `glibc/` |

Each build is from one exact version, checked by its commit or checksum. The patches used are beside the scripts,
and every archive has its licences and says what it was built from. This repository is not affiliated with these
projects.
