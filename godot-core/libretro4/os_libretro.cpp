#include "os_libretro.h"

#include "core/os/main_loop.h"
#include "main/main.h"

#include <cstdlib>

namespace {
constexpr bool UNPACKS_BPTC = GODOT_VERSION_MINOR >= 4;
} // namespace

std::vector<std::string> OS_Libretro::get_arguments() {
	return { "--display-driver", "libretro", "--audio-driver", "Libretro", "--rendering-method", "gl_compatibility",
		"--rendering-driver", "opengl3", "--render-thread", "safe" };
}

bool OS_Libretro::begin_game() {
#if GODOT_VERSION_MINOR < 3
	const bool is_started = Main::start();
#else
	const bool is_started = Main::start() == EXIT_SUCCESS;
#endif
	if (!is_started || !main_loop) {
		return false;
	}
	main_loop->initialize();
	return true;
}

void OS_Libretro::end_game() {
	if (main_loop) {
		main_loop->finalize();
	}
}

void OS_Libretro::initialize() {
	OS_Unix::initialize_core();
	DisplayServerLibretro::register_libretro_driver();
}

void OS_Libretro::finalize() {
	delete_main_loop();
}

void OS_Libretro::set_main_loop(MainLoop *p_main_loop) {
	main_loop = p_main_loop;
}

void OS_Libretro::delete_main_loop() {
	if (main_loop) {
		memdelete(main_loop);
	}
	main_loop = nullptr;
}

bool OS_Libretro::_check_internal_feature_support(const String &p_feature) {
	if (p_feature == "s3tc" || p_feature == "bptc") {
		// Why whatever the graphics chip has: many pictures of a game for a computer are in these formats alone. Godot
		// opens them only where they are supported, and unpacks them itself for a chip that does not know them.
		return p_feature == "s3tc" || UNPACKS_BPTC;
	}
	if (p_feature == "mobile") {
		return libretro::host.is_phone;
	}
	if (p_feature == "pc" || p_feature == "linuxbsd") {
		return !libretro::host.is_phone;
	}
	return p_feature == "system_fonts";
}

void OS_Libretro::set_renderer(const String &p_method, const String &p_driver) {
	OS_Libretro *os = static_cast<OS_Libretro *>(get_singleton());
#if GODOT_VERSION_MINOR < 7
	os->set_current_rendering_method(p_method);
	os->set_current_rendering_driver_name(p_driver);
#else
	os->set_current_rendering_method(p_method, RENDERING_SOURCE_FALLBACK);
	os->set_current_rendering_driver_name(p_driver, RENDERING_SOURCE_FALLBACK);
#endif
}

Error OS_Libretro::get_entropy(uint8_t *r_buffer, int p_bytes) {
	// On Android it is seeded by the system, and cannot fail.
	arc4random_buf(r_buffer, p_bytes);
	return OK;
}

void OS_Libretro::alert(const String &p_alert, const String &p_title) {
	::print_error(p_title + ": " + p_alert);
}

OS_Libretro::OS_Libretro(const libretro::Folders &p_folders) :
		saves(String::utf8(p_folders.saves)), settings(String::utf8(p_folders.settings)) {
	AudioDriverManager::add_driver(&audio_driver);
}
