#pragma once

#include "audio_driver_libretro.h"
#include "display_server_libretro.h"
#include "godot_version.h"
#include "libretro_host.h"
#include "system_fonts.h"

#include "drivers/unix/os_unix.h"

#include <string>
#include <vector>

// To a game it is Linux: that is what the games it plays were made for, next to Windows.
class OS_Libretro : public OS_Unix {
	MainLoop *main_loop = nullptr;
	AudioDriverLibretro audio_driver;
	SystemFonts fonts;
	String saves;
	String settings;

protected:
	void initialize() override;
	void initialize_joypads() override {}
	void finalize() override;
	void set_main_loop(MainLoop *p_main_loop) override;
	void delete_main_loop() override;
	bool _check_internal_feature_support(const String &p_feature) override;

public:
	String get_name() const override { return libretro::host.is_phone ? "Android" : "Linux"; }
	MainLoop *get_main_loop() const override { return main_loop; }

	// The same places as on a computer with Windows, so a game finds the saves from there.
	String get_godot_dir_name() const override { return String(GODOT_VERSION_SHORT_NAME).capitalize(); }
	String get_data_path() const override { return saves; }
	String get_config_path() const override { return settings; }
	String get_cache_path() const override { return settings; }

	// The front end decides when the next picture is due.
#if GODOT_VERSION_MINOR < 5
	void add_frame_delay(bool p_can_draw) override {}
#else
	void add_frame_delay(bool p_can_draw, bool p_wake_for_events) override {}
#endif

	Vector<String> get_system_fonts() const override { return fonts.get_system_fonts(); }
	String get_system_font_path(const String &p_font_name, int p_weight = 400, int p_stretch = 100, bool p_italic = false) const override {
		return fonts.get_system_font_path(p_font_name, p_weight, p_stretch, p_italic);
	}
	Vector<String> get_system_font_path_for_text(const String &p_font_name, const String &p_text, const String &p_locale = String(), const String &p_script = String(), int p_weight = 400, int p_stretch = 100, bool p_italic = false) const override {
		return fonts.get_system_font_path_for_text(p_font_name, p_text, p_locale, p_script, p_weight, p_stretch, p_italic);
	}

	Error get_entropy(uint8_t *r_buffer, int p_bytes) override;
	void alert(const String &p_alert, const String &p_title = "ALERT!") override;
#if GODOT_VERSION_MINOR < 3
	Error shell_open(String p_uri) override { return ERR_UNAVAILABLE; }
#else
	Error shell_open(const String &p_uri) override { return ERR_UNAVAILABLE; }
#endif

	// What the core of libretro asks of every version.
	static std::vector<std::string> get_arguments();
	DisplayServerLibretro &get_window() { return *DisplayServerLibretro::get_singleton(); }
	bool begin_game();
	void end_game();
	void give_sound() { audio_driver.give_with_picture(); }

	// Why here: before 4.4 nothing else than the platform's own class may say what Godot draws with.
	static void set_renderer(const String &p_method, const String &p_driver);

	explicit OS_Libretro(const libretro::Folders &p_folders);
};
