#pragma once

#include "audio_driver_libretro.h"
#include "godot_version.h"
#include "libretro_host.h"

#include "drivers/unix/os_unix.h"
#include "main/input_default.h"
#include "servers/visual_server.h"

#include <set>
#include <string>
#include <vector>

// The system, and its one window: what is drawn goes to the front end, and input comes from there.
// To a game it is Linux: that is what the games it plays were made for, next to Windows.
class OS_Libretro : public OS_Unix {
	MainLoop *main_loop = nullptr;
	VisualServer *visual_server = nullptr;
	InputDefault *input = nullptr;
	AudioDriverLibretro audio_driver;
	String saves;
	String settings;

	VideoMode window;
	int video_driver = VIDEO_DRIVER_GLES3;
	MouseMode mouse_mode = MOUSE_MODE_VISIBLE;

	Point2 mouse_position;
	int mouse_buttons = 0;
	// By the number that libretro gives them.
	std::set<unsigned> held_keys;

	struct Click {
		int button = 0;
		uint64_t at_ms = 0;
		Point2 position;
	};
	Click last_click;

	bool has_gamepad = false;
	bool has_drawn = false;

	bool start_drawing();
	void draw_into_front_end();
	void set_size(const Size2 &p_size);
	void read_mouse();
	void read_mouse_button(int p_button, bool p_is_down);
	void read_gamepad();

protected:
	Error initialize(const VideoMode &p_desired, int p_video_driver, int p_audio_driver) override;
	void finalize() override;
	void set_main_loop(MainLoop *p_main_loop) override;
	void delete_main_loop() override;
	bool _check_internal_feature_support(const String &p_feature) override;

public:
	String get_name() const override { return "X11"; }
	MainLoop *get_main_loop() const override { return main_loop; }

	// The same places as on a computer with Windows, so a game finds the saves from there.
	String get_godot_dir_name() const override { return String(VERSION_SHORT_NAME).capitalize(); }
	String get_data_path() const override { return saves; }
	String get_config_path() const override { return settings; }
	String get_cache_path() const override { return settings; }

#if VERSION_MINOR >= 2
	// The front end decides when the next picture is due.
	void add_frame_delay(bool p_can_draw) override {}
#endif

#if VERSION_MINOR >= 5
	Error get_entropy(uint8_t *r_buffer, int p_bytes) override;
	float get_screen_refresh_rate(int p_screen = -1) const override { return libretro::FRAMES_PER_SECOND; }
#endif
	Error shell_open(String p_uri) override { return ERR_UNAVAILABLE; }

	int get_current_video_driver() const override { return video_driver; }
	bool can_draw() const override { return true; }
	void swap_buffers() override { has_drawn = true; }

	void set_window_title(const String &p_title) override {}
	void set_video_mode(const VideoMode &p_video_mode, int p_screen = 0) override;
	VideoMode get_video_mode(int p_screen = 0) const override { return window; }
	void get_fullscreen_mode_list(List<VideoMode> *p_list, int p_screen = 0) const override { p_list->push_back(window); }
	Size2 get_window_size() const override { return Size2(window.width, window.height); }
	void set_window_size(const Size2 p_size) override;
	void set_window_fullscreen(bool p_enabled) override { window.fullscreen = p_enabled; }
	bool is_window_fullscreen() const override { return window.fullscreen; }
	bool is_window_maximized() const override { return false; }
	Size2 get_screen_size(int p_screen = -1) const override;

	void set_mouse_mode(MouseMode p_mode) override { mouse_mode = p_mode; }
	MouseMode get_mouse_mode() const override { return mouse_mode; }
	Point2 get_mouse_position() const override { return mouse_position; }
	int get_mouse_button_state() const override { return mouse_buttons; }

	// What the core of libretro asks of every version.
	static std::vector<std::string> get_arguments();
	OS_Libretro &get_window() { return *this; }
	bool begin_game();
	void end_game();
	void give_sound() { audio_driver.give_sound(); }
	void press_key(bool p_is_down, unsigned p_key, uint32_t p_character);
	void process_events();
	void ask_to_close();
	// Gives the front end what was drawn since the last time.
	void show();

	explicit OS_Libretro(const libretro::Folders &p_folders);
};
