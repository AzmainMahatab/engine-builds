#include "os_libretro.h"

#include "core/os/input_event.h"
#include "core/os/keyboard.h"
#include "core/os/main_loop.h"
#include "core/project_settings.h"
#include "drivers/gles2/rasterizer_gles2.h"
#include "drivers/gles3/rasterizer_gles3.h"
#include "main/main.h"
#include "servers/visual/visual_server_raster.h"
#include "servers/visual/visual_server_wrap_mt.h"

#include <cstdlib>
#include <iterator>
#include <utility>

using namespace libretro;

namespace {

// Why not larger: the front end reads each picture back from the graphics chip.
constexpr int SCREEN_WIDTH = 1280;
constexpr int SCREEN_HEIGHT = 720;
constexpr int LONGEST_SIDE = 4096;

// A game that asks for a small window and stretches what it shows gets a larger one, for sharper edges and letters.
Size2 enlarged(const Size2 &p_size) {
	const String setting = "display/window/stretch/mode";
	// Why asked for: it has no value of its own before the first scene is made.
	const bool is_stretched = ProjectSettings::get_singleton()->has_setting(setting) && String(GLOBAL_GET(setting)) != "disabled";
	if (!is_stretched || p_size.x < 1 || p_size.y < 1) {
		return p_size;
	}
	const int times = MIN(SCREEN_WIDTH / int(p_size.x), SCREEN_HEIGHT / int(p_size.y));
	return p_size * MAX(1, times);
}

// In the order of libretro, by where they are on a gamepad.
constexpr int GAMEPAD[] = {
	JOY_XBOX_A,
	JOY_XBOX_X,
	JOY_SELECT,
	JOY_START,
	JOY_DPAD_UP,
	JOY_DPAD_DOWN,
	JOY_DPAD_LEFT,
	JOY_DPAD_RIGHT,
	JOY_XBOX_B,
	JOY_XBOX_Y,
	JOY_L,
	JOY_R,
	JOY_L2,
	JOY_R2,
	JOY_L3,
	JOY_R3,
};

// From the number of libretro, which is that of SDL 1.
unsigned key_of(unsigned p_key) {
	if (p_key >= 'a' && p_key <= 'z') {
		return p_key - 'a' + 'A';
	}
	if (p_key >= 256 && p_key <= 265) {
		return KEY_KP_0 + p_key - 256;
	}
	if (p_key >= 282 && p_key <= 296) {
		return KEY_F1 + p_key - 282;
	}
	switch (p_key) {
		case 8:
			return KEY_BACKSPACE;
		case 9:
			return KEY_TAB;
		case 12:
			return KEY_CLEAR;
		case 13:
			return KEY_ENTER;
		case 19:
			return KEY_PAUSE;
		case 27:
			return KEY_ESCAPE;
		case 127:
			return KEY_DELETE;
		case 266:
			return KEY_KP_PERIOD;
		case 267:
			return KEY_KP_DIVIDE;
		case 268:
			return KEY_KP_MULTIPLY;
		case 269:
			return KEY_KP_SUBTRACT;
		case 270:
			return KEY_KP_ADD;
		case 271:
			return KEY_KP_ENTER;
		case 273:
			return KEY_UP;
		case 274:
			return KEY_DOWN;
		case 275:
			return KEY_RIGHT;
		case 276:
			return KEY_LEFT;
		case 277:
			return KEY_INSERT;
		case 278:
			return KEY_HOME;
		case 279:
			return KEY_END;
		case 280:
			return KEY_PAGEUP;
		case 281:
			return KEY_PAGEDOWN;
		case 300:
			return KEY_NUMLOCK;
		case 301:
			return KEY_CAPSLOCK;
		case 302:
			return KEY_SCROLLLOCK;
		case 303:
		case 304:
			return KEY_SHIFT;
		case 305:
		case 306:
			return KEY_CONTROL;
		case 307:
		case 308:
			return KEY_ALT;
		case 309:
		case 310:
		case 311:
		case 312:
			return KEY_META;
		case 316:
			return KEY_PRINT;
		case 319:
			return KEY_MENU;
		default:
			// The other signs of a keyboard have the same number in both.
			return p_key >= ' ' && p_key < 127 ? p_key : 0;
	}
}

} // namespace

std::vector<std::string> OS_Libretro::get_arguments() {
	return { "--audio-driver", "Libretro", "--render-thread", "safe" };
}

// With the renderer that the game was made for. The one for OpenGL ES 2 works in a context of version 3 as well.
bool OS_Libretro::start_drawing() {
	if (video_driver == VIDEO_DRIVER_GLES3) {
		if (RasterizerGLES3::is_viable() != OK) {
			return false;
		}
		RasterizerGLES3::register_config();
		RasterizerGLES3::make_current();
		return true;
	}
	if (RasterizerGLES2::is_viable() != OK) {
		return false;
	}
	RasterizerGLES2::register_config();
	RasterizerGLES2::make_current();
	return true;
}

void OS_Libretro::draw_into_front_end() {
	const unsigned target = host.graphics.get_current_framebuffer();
	RasterizerStorageGLES3::system_fbo = target;
	RasterizerStorageGLES2::system_fbo = target;
}

Error OS_Libretro::initialize(const VideoMode &p_desired, int p_video_driver, int p_audio_driver) {
	window = p_desired;
	video_driver = p_video_driver;
	set_size(enlarged(Size2(p_desired.width, p_desired.height)));
	if (!start_drawing()) {
		return ERR_UNAVAILABLE;
	}
	visual_server = memnew(VisualServerRaster);
	if (get_render_thread_mode() != RENDER_THREAD_UNSAFE) {
		visual_server = memnew(VisualServerWrapMT(visual_server, false));
	}
	visual_server->init();
	draw_into_front_end();
	AudioDriverManager::initialize(p_audio_driver);
	input = memnew(InputDefault);
	return OK;
}

void OS_Libretro::finalize() {
	delete_main_loop();
	memdelete(input);
	input = nullptr;
	visual_server->finish();
	memdelete(visual_server);
	visual_server = nullptr;
}

void OS_Libretro::set_main_loop(MainLoop *p_main_loop) {
	main_loop = p_main_loop;
	input->set_main_loop(p_main_loop);
}

void OS_Libretro::delete_main_loop() {
	if (main_loop) {
		memdelete(main_loop);
	}
	main_loop = nullptr;
}

bool OS_Libretro::_check_internal_feature_support(const String &p_feature) {
	// Why S3TC whatever the graphics chip has: many pictures of a game for a computer are in this format alone. Godot
	// opens them only where it is supported, and unpacks them itself for a chip that does not know it.
	return p_feature == "s3tc" || p_feature == (libretro::host.is_phone ? "mobile" : "pc");
}

#if VERSION_MINOR >= 6
Error OS_Libretro::get_entropy(uint8_t *r_buffer, int p_bytes) {
	// On Android it is seeded by the system, and cannot fail.
	arc4random_buf(r_buffer, p_bytes);
	return OK;
}
#endif

void OS_Libretro::set_size(const Size2 &p_size) {
	window.width = CLAMP(int(p_size.x), 1, LONGEST_SIDE);
	window.height = CLAMP(int(p_size.y), 1, LONGEST_SIDE);
	announce_size(window.width, window.height);
}

void OS_Libretro::set_window_size(const Size2 p_size) {
	set_size(enlarged(p_size));
}

void OS_Libretro::set_video_mode(const VideoMode &p_video_mode, int p_screen) {
	window = p_video_mode;
	set_size(enlarged(Size2(p_video_mode.width, p_video_mode.height)));
}

Size2 OS_Libretro::get_screen_size(int p_screen) const {
	return Size2(MAX(window.width, SCREEN_WIDTH), MAX(window.height, SCREEN_HEIGHT));
}

bool OS_Libretro::begin_game() {
	if (!Main::start() || !main_loop) {
		return false;
	}
	main_loop->init();
	return true;
}

void OS_Libretro::end_game() {
	if (main_loop) {
		main_loop->finish();
	}
}

void OS_Libretro::press_key(bool p_is_down, unsigned p_key, uint32_t p_character) {
	const unsigned key = key_of(p_key);
	const bool is_text = p_character >= ' ' && p_character != 127;
	if (!key && !is_text) {
		return;
	}
	Ref<InputEventKey> event;
	event.instance();
	event->set_pressed(p_is_down);
	event->set_echo(p_is_down && held_keys.count(p_key));
	event->set_scancode(key);
	event->set_physical_scancode(key);
	event->set_unicode(p_is_down && is_text ? p_character : 0);
	if (p_is_down && p_key) {
		held_keys.insert(p_key);
	} else {
		held_keys.erase(p_key);
	}
	event->set_shift(key != KEY_SHIFT && input->is_key_pressed(KEY_SHIFT));
	event->set_control(key != KEY_CONTROL && input->is_key_pressed(KEY_CONTROL));
	event->set_alt(key != KEY_ALT && input->is_key_pressed(KEY_ALT));
	input->parse_input_event(event);
}

void OS_Libretro::read_mouse() {
	const Point2 position = Point2(host.pointer(POINTER_X), host.pointer(POINTER_Y)) * get_window_size();
	const FingerLook::Look look = finger_look.follow(get_ticks_msec(), host.fingers(), position.x, position.y, window.height);
	read_touches(position);
	if (mouse_mode == MOUSE_MODE_CAPTURED && look.is_by_finger) {
		move_mouse(position, Point2(look.x, look.y));
		read_mouse_button(BUTTON_LEFT, look.is_left_held);
		read_mouse_button(BUTTON_RIGHT, look.is_right_held);
		return;
	}
	if (mouse_mode != MOUSE_MODE_CAPTURED) {
		finger_look.forget();
	}
	if (touches.is_touched()) {
		// Godot makes a mouse of the first finger itself.
		mouse_position = position;
		input->set_mouse_position(position);
		read_mouse_button(BUTTON_LEFT, false);
		read_mouse_button(BUTTON_RIGHT, false);
		return;
	}
	move_mouse(position, position - mouse_position);
	read_mouse_button(BUTTON_LEFT, host.is_left_pressed());
	read_mouse_button(BUTTON_RIGHT, host.input(DEVICE_MOUSE, 0, MOUSE_RIGHT));
}

void OS_Libretro::read_touches(const Point2 &p_position) {
	Touch there[TOUCHES];
	host.read_touches(window.width, window.height, there);
	const bool is_captured = mouse_mode == MOUSE_MODE_CAPTURED;
	const bool is_first = !touches.is_touched() && there[0].landing;
	if (is_first && !is_captured && input->is_emulating_mouse_from_touch()) {
		// Why: a game for a mouse may look at what is under it before it is pressed.
		move_mouse(p_position, p_position - mouse_position);
	}
	touches.follow(get_ticks_msec(), there, is_captured, window.height, [this](const Touches::Change &p_change) { tell_touch(p_change); });
}

void OS_Libretro::tell_touch(const Touches::Change &p_change) {
	const Point2 position(p_change.x, p_change.y);
	if (p_change.kind == Touches::Kind::DRAWN) {
		Ref<InputEventScreenDrag> drag;
		drag.instance();
		drag->set_index(p_change.finger);
		drag->set_position(position);
		drag->set_relative(Vector2(p_change.way_x, p_change.way_y));
		input->parse_input_event(drag);
		return;
	}
	Ref<InputEventScreenTouch> touch;
	touch.instance();
	touch->set_index(p_change.finger);
	touch->set_position(position);
	touch->set_pressed(p_change.kind == Touches::Kind::DOWN);
#if VERSION_MINOR >= 6
	touch->set_double_tap(p_change.is_double);
#endif
	input->parse_input_event(touch);
#if VERSION_MINOR < 6
	// Why: this version knows no double tap, so the mouse that it makes of a finger has no double click.
	if (p_change.is_double && input->is_emulating_mouse_from_touch()) {
		Ref<InputEventMouseButton> click;
		click.instance();
		click->set_position(position);
		click->set_global_position(position);
		click->set_button_index(BUTTON_LEFT);
		click->set_button_mask(BUTTON_MASK_LEFT);
		click->set_pressed(true);
		click->set_doubleclick(true);
		input->parse_input_event(click);
	}
#endif
}

void OS_Libretro::move_mouse(const Point2 &p_position, const Point2 &p_way) {
	mouse_position = p_position;
	if (p_way == Point2()) {
		return;
	}
	// As on a computer, where a captured mouse stays in the middle.
	const Point2 shown = mouse_mode == MOUSE_MODE_CAPTURED ? get_window_size() / 2 : p_position;
	input->set_mouse_position(shown);
	Ref<InputEventMouseMotion> event;
	event.instance();
	event->set_position(shown);
	event->set_global_position(shown);
	event->set_relative(p_way);
	event->set_speed(input->get_last_mouse_speed());
	event->set_button_mask(mouse_buttons);
	event->set_pressure(mouse_buttons & BUTTON_MASK_LEFT ? 1 : 0);
	input->parse_input_event(event);
}

void OS_Libretro::read_mouse_button(int p_button, bool p_is_down) {
	const int flag = 1 << (p_button - 1);
	if (bool(mouse_buttons & flag) == p_is_down) {
		return;
	}
	mouse_buttons ^= flag;
	Ref<InputEventMouseButton> event;
	event.instance();
	event->set_position(mouse_position);
	event->set_global_position(mouse_position);
	event->set_button_index(p_button);
	event->set_button_mask(mouse_buttons);
	event->set_pressed(p_is_down);
	if (p_is_down) {
		const uint64_t now = get_ticks_msec();
		const bool is_double = p_button == last_click.button && now - last_click.at_ms < DOUBLE_CLICK_MS &&
				mouse_position.distance_to(last_click.position) < DOUBLE_CLICK_DISTANCE;
		event->set_doubleclick(is_double);
		// Why without a button after a double one: a third click is a new first one.
		last_click = { is_double ? 0 : p_button, now, mouse_position };
	}
	input->parse_input_event(event);
}

void OS_Libretro::read_gamepad() {
	// Why not from the start: many games show the buttons of a gamepad, and take no mouse, as soon as there is one.
	if (!has_gamepad) {
		if (!host.is_gamepad_used()) {
			return;
		}
		has_gamepad = true;
		input->joy_connection_changed(0, true, "Gamepad");
	}
	for (unsigned button = 0; button < std::size(GAMEPAD); button++) {
		input->joy_button(0, GAMEPAD[button], host.input(DEVICE_JOYPAD, 0, button));
	}
	input->joy_axis(0, JOY_ANALOG_LX, host.axis(ANALOG_LEFT, ANALOG_X));
	input->joy_axis(0, JOY_ANALOG_LY, host.axis(ANALOG_LEFT, ANALOG_Y));
	input->joy_axis(0, JOY_ANALOG_RX, host.axis(ANALOG_RIGHT, ANALOG_X));
	input->joy_axis(0, JOY_ANALOG_RY, host.axis(ANALOG_RIGHT, ANALOG_Y));
	input->joy_axis(0, JOY_ANALOG_L2, host.trigger(JOYPAD_L2));
	input->joy_axis(0, JOY_ANALOG_R2, host.trigger(JOYPAD_R2));
}

void OS_Libretro::process_events() {
	draw_into_front_end();
	read_mouse();
	read_gamepad();
	input->flush_buffered_events();
}

void OS_Libretro::ask_to_close() {
	main_loop->notification(MainLoop::NOTIFICATION_WM_QUIT_REQUEST);
}

void OS_Libretro::show() {
	// Why without rows: a game that shows the same again is not drawn again.
	const void *drawn_by_chip = reinterpret_cast<const void *>(-1);
	host.video(std::exchange(has_drawn, false) ? drawn_by_chip : nullptr, window.width, window.height, 0);
}

OS_Libretro::OS_Libretro(const Folders &p_folders) :
		saves(String::utf8(p_folders.saves)), settings(String::utf8(p_folders.settings)) {
	AudioDriverManager::add_driver(&audio_driver);
}
