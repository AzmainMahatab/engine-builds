#pragma once

#include "audio_driver_libretro.h"
#include "libretro_host.h"

#include "core/version.h"
#include "drivers/unix/os_unix.h"

// To a game it is Linux: that is what the games it plays were made for, next to Windows.
class OS_Libretro : public OS_Unix {
	MainLoop *main_loop = nullptr;
	AudioDriverLibretro audio_driver;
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
	String get_name() const override { return "Linux"; }
	MainLoop *get_main_loop() const override { return main_loop; }

	// The same places as on a computer with Windows, so a game finds the saves from there.
	String get_godot_dir_name() const override { return GODOT_VERSION_NAME; }
	String get_data_path() const override { return saves; }
	String get_config_path() const override { return settings; }
	String get_cache_path() const override { return settings; }

	// The front end decides when the next picture is due.
	void add_frame_delay(bool p_can_draw, bool p_wake_for_events) override {}

	Error get_entropy(uint8_t *r_buffer, int p_bytes) override;
	void alert(const String &p_alert, const String &p_title = "ALERT!") override;
	Error shell_open(const String &p_uri) override { return ERR_UNAVAILABLE; }

	void give_sound() { audio_driver.give_sound(); }

	explicit OS_Libretro(const libretro::Folders &p_folders);
};
