#pragma once

#include "godot_version.h"
#include "finger_look.h"
#include "libretro_host.h"
#include "vulkan_window_libretro.h"

#include "core/input/input_enums.h"
#include "core/templates/hash_set.h"

#if GODOT_VERSION_MINOR < 3
class RenderingDeviceVulkan;
using GodotDevice = RenderingDeviceVulkan;
#else
class RenderingDevice;
using GodotDevice = RenderingDevice;
#endif

// One window without a system for it: what is drawn goes to the front end, and input comes from there.
// Why it builds on the headless one: whatever a window needs a desktop for does nothing there either.
class DisplayServerLibretro : public DisplayServerHeadless {
	GDSOFTCLASS(DisplayServerLibretro, DisplayServerHeadless);

	Size2i window_size;
	DisplayServerEnums::WindowMode window_mode;
	DisplayServerEnums::MouseMode mouse_mode = DisplayServerEnums::MOUSE_MODE_VISIBLE;
	ObjectID window_attached;
	Callable rect_changed;
	Callable window_event;
	Callable input_event;
	Callable input_text;

	Point2 mouse_position;
	BitField<MouseButtonMask> mouse_buttons = MouseButtonMask::NONE;
	// By the number that libretro gives them.
	HashSet<uint32_t> held_keys;

	struct Click {
		MouseButton button = MouseButton::NONE;
		uint64_t at_ms = 0;
		Point2 position;
	};
	Click last_click;
	libretro::FingerLook finger_look;
	libretro::Touches touches;

	bool has_gamepad = false;
	bool has_drawn = false;

#ifdef VULKAN_ENABLED
	VulkanWindowLibretro *vulkan_window = nullptr;
	GodotDevice *rendering_device = nullptr;

	bool draw_with_vulkan(const String &p_method);
	void stop_vulkan();
#endif
	void draw_with_opengl();

	static Vector<String> get_rendering_drivers();
	static DisplayServer *create(const String &p_rendering_driver, DisplayServerEnums::WindowMode p_mode, DisplayServerEnums::VSyncMode p_vsync_mode, uint32_t p_flags, const Vector2i *p_position, const Vector2i &p_resolution, int p_screen, LIBRETRO_WINDOW_OF_NOBODY Error &r_error);
	static void dispatch(const Ref<InputEvent> &p_event);

	void set_size(const Size2i &p_size);
	void read_mouse();
	void read_touches(const Point2 &p_position);
	void tell_touch(const libretro::Touches::Change &p_change);
	void move_mouse(const Point2 &p_position, const Point2 &p_way);
	bool is_captured() const;
	void read_mouse_button(MouseButton p_button, bool p_is_down);
	void read_gamepad();

public:
	static void register_libretro_driver();
	static DisplayServerLibretro *get_singleton() { return static_cast<DisplayServerLibretro *>(DisplayServer::get_singleton()); }

	void press_key(bool p_is_down, unsigned p_key, char32_t p_character);
	void ask_to_close();
	// Gives the front end what was drawn since the last time.
	void show();

	bool has_feature(DisplayServerEnums::Feature p_feature) const override {
		return p_feature == DisplayServerEnums::FEATURE_MOUSE || p_feature == DisplayServerEnums::FEATURE_VIRTUAL_KEYBOARD ||
				(p_feature == DisplayServerEnums::FEATURE_TOUCHSCREEN && libretro::host.has_touch_screen);
	}
	bool is_touchscreen_available() const override { return libretro::host.has_touch_screen || DisplayServer::is_touchscreen_available(); }
	String get_name() const override { return "libretro"; }

	void virtual_keyboard_show(const String &p_existing_text, const Rect2 &p_screen_rect = Rect2(), DisplayServerEnums::VirtualKeyboardType p_type = DisplayServerEnums::KEYBOARD_TYPE_DEFAULT, int p_max_length = -1, int p_cursor_start = -1, int p_cursor_end = -1) override { libretro::host.want_text(true); }
	void virtual_keyboard_hide() override { libretro::host.want_text(false); }
	int virtual_keyboard_get_height() const override { return 0; }

	int get_screen_count() const override { return 1; }
	Size2i screen_get_size(int p_screen = DisplayServerEnums::SCREEN_OF_MAIN_WINDOW) const override;
	Rect2i screen_get_usable_rect(int p_screen = DisplayServerEnums::SCREEN_OF_MAIN_WINDOW) const override;
	float screen_get_refresh_rate(int p_screen = DisplayServerEnums::SCREEN_OF_MAIN_WINDOW) const override;

	Vector<DisplayServerEnums::WindowID> get_window_list() const override;
	void window_attach_instance_id(ObjectID p_instance, DisplayServerEnums::WindowID p_window = DisplayServerEnums::MAIN_WINDOW_ID) override { window_attached = p_instance; }
	ObjectID window_get_attached_instance_id(DisplayServerEnums::WindowID p_window = DisplayServerEnums::MAIN_WINDOW_ID) const override { return window_attached; }
	void window_set_rect_changed_callback(const Callable &p_callable, DisplayServerEnums::WindowID p_window = DisplayServerEnums::MAIN_WINDOW_ID) override { rect_changed = p_callable; }
	void window_set_window_event_callback(const Callable &p_callable, DisplayServerEnums::WindowID p_window = DisplayServerEnums::MAIN_WINDOW_ID) override { window_event = p_callable; }
	void window_set_input_event_callback(const Callable &p_callable, DisplayServerEnums::WindowID p_window = DisplayServerEnums::MAIN_WINDOW_ID) override { input_event = p_callable; }
	void window_set_input_text_callback(const Callable &p_callable, DisplayServerEnums::WindowID p_window = DisplayServerEnums::MAIN_WINDOW_ID) override { input_text = p_callable; }

	int window_get_current_screen(DisplayServerEnums::WindowID p_window = DisplayServerEnums::MAIN_WINDOW_ID) const override { return 0; }
	void window_set_size(const Size2i p_size, DisplayServerEnums::WindowID p_window = DisplayServerEnums::MAIN_WINDOW_ID) override;
	Size2i window_get_size(DisplayServerEnums::WindowID p_window = DisplayServerEnums::MAIN_WINDOW_ID) const override { return window_size; }
	Size2i window_get_size_with_decorations(DisplayServerEnums::WindowID p_window = DisplayServerEnums::MAIN_WINDOW_ID) const override { return window_size; }
	void window_set_mode(DisplayServerEnums::WindowMode p_mode, DisplayServerEnums::WindowID p_window = DisplayServerEnums::MAIN_WINDOW_ID) override { window_mode = p_mode; }
	DisplayServerEnums::WindowMode window_get_mode(DisplayServerEnums::WindowID p_window = DisplayServerEnums::MAIN_WINDOW_ID) const override { return window_mode; }
	bool window_can_draw(DisplayServerEnums::WindowID p_window = DisplayServerEnums::MAIN_WINDOW_ID) const override { return true; }
	bool can_any_window_draw() const override { return true; }

	void mouse_set_mode(DisplayServerEnums::MouseMode p_mode) override { mouse_mode = p_mode; }
	DisplayServerEnums::MouseMode mouse_get_mode() const override { return mouse_mode; }
	Point2i mouse_get_position() const override { return mouse_position; }
	BitField<MouseButtonMask> mouse_get_button_state() const override { return mouse_buttons; }

	void swap_buffers() override { has_drawn = true; }
	void process_events() override;

	DisplayServerLibretro(DisplayServerEnums::WindowMode p_mode, const Size2i &p_resolution);
	~DisplayServerLibretro() override;
};
