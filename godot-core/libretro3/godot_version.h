#pragma once

// What the shared part asks for by the names of Godot 4.

#include "core/engine.h"
#include "core/version.h"
#include "servers/audio_server.h"

#define GODOT_VERSION_NUMBER VERSION_NUMBER

// That the game sets itself, or 0.
inline int most_frames_per_second() {
	return Engine::get_singleton()->get_target_fps();
}
