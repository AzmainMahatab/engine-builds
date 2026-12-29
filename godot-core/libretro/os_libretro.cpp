#include "os_libretro.h"

#include "display_server_libretro.h"

#include "core/os/main_loop.h"

#include <cstdlib>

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
	return p_feature == "system_fonts" || p_feature == "pc" || p_feature == "linux" || p_feature == "linuxbsd";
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
