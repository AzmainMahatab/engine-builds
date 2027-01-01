#pragma once

// What had another name or place in older versions of Godot 4, by the names of today.

#include "core/config/engine.h"
#include "core/version.h"

#ifndef GODOT_VERSION_MINOR // Before 4.5.
#define GODOT_VERSION_MINOR VERSION_MINOR
#define GODOT_VERSION_NUMBER VERSION_NUMBER
#define GODOT_VERSION_SHORT_NAME VERSION_SHORT_NAME
#endif

#if __has_include("servers/audio/audio_driver.h")
#include "servers/audio/audio_driver.h"
#elif __has_include("servers/audio/audio_server.h")
#include "servers/audio/audio_server.h"
#else
#include "servers/audio_server.h"
#endif

#if __has_include("servers/display/display_server_headless.h")
#include "servers/display/display_server_headless.h"
#else
#include "servers/display_server_headless.h"
#endif

#if GODOT_VERSION_MINOR < 7
using DisplayServerEnums = DisplayServer;
#endif

// Before 4.5 only classes that scripts know were told apart by name.
#ifndef GDSOFTCLASS
#define GDSOFTCLASS(m_class, m_inherits) static_assert(true)
#endif

// The parameters of a function that makes a window which say whose it is.
#if GODOT_VERSION_MINOR < 3
#define LIBRETRO_WINDOW_OF_NOBODY
#elif GODOT_VERSION_MINOR < 4
#define LIBRETRO_WINDOW_OF_NOBODY DisplayServerEnums::Context,
#else
#define LIBRETRO_WINDOW_OF_NOBODY DisplayServerEnums::Context, int64_t,
#endif

// That the game sets itself, or 0.
inline int most_frames_per_second() {
	return Engine::get_singleton()->get_max_fps();
}
