#include "display_server_libretro.h"

#include "libretro_host.h"
#include "os_libretro.h"
#include "platform_egl.h"

#include "core/config/engine.h"
#include "core/config/project_settings.h"
#include "core/input/input.h"
#include "core/input/input_event.h"
#include "core/os/os.h"
#include "drivers/gles3/rasterizer_gles3.h"
#include "drivers/gles3/storage/texture_storage.h"
#ifdef VULKAN_ENABLED
#include "servers/rendering/renderer_rd/renderer_compositor_rd.h"
#if GODOT_VERSION_MINOR < 3
#include "drivers/vulkan/rendering_device_vulkan.h"
#else
#include "servers/rendering/rendering_device.h"
#endif
#endif

#include <iterator>
#include <utility>

using namespace libretro;

namespace {

// Why not larger: the front end reads each picture back from the graphics chip.
const Size2i SCREEN(1280, 720);
constexpr int LONGEST_SIDE = 4096;

// A game that asks for a small window and stretches what it shows gets a larger one, for sharper edges and letters.
Size2i enlarged(const Size2i &p_size) {
	if (String(GLOBAL_GET("display/window/stretch/mode")) == "disabled" || p_size.x < 1 || p_size.y < 1) {
		return p_size;
	}
	return p_size * MAX(1, MIN(SCREEN.x / p_size.x, SCREEN.y / p_size.y));
}

// In the order of libretro, by where they are on a gamepad.
constexpr JoyButton GAMEPAD[] = {
	JoyButton::A,
	JoyButton::X,
	JoyButton::BACK,
	JoyButton::START,
	JoyButton::DPAD_UP,
	JoyButton::DPAD_DOWN,
	JoyButton::DPAD_LEFT,
	JoyButton::DPAD_RIGHT,
	JoyButton::B,
	JoyButton::Y,
	JoyButton::LEFT_SHOULDER,
	JoyButton::RIGHT_SHOULDER,
	JoyButton::INVALID, // L2 and R2 are axes.
	JoyButton::INVALID,
	JoyButton::LEFT_STICK,
	JoyButton::RIGHT_STICK,
};

// From the number of libretro, which is that of SDL 1.
Key key_of(unsigned p_key) {
	if (p_key >= 'a' && p_key <= 'z') {
		return Key(p_key - 'a' + 'A');
	}
	if (p_key >= 256 && p_key <= 265) {
		return Key(unsigned(Key::KP_0) + p_key - 256);
	}
	if (p_key >= 282 && p_key <= 296) {
		return Key(unsigned(Key::F1) + p_key - 282);
	}
	switch (p_key) {
		case 8:
			return Key::BACKSPACE;
		case 9:
			return Key::TAB;
		case 12:
			return Key::CLEAR;
		case 13:
			return Key::ENTER;
		case 19:
			return Key::PAUSE;
		case 27:
			return Key::ESCAPE;
		case 127:
			return Key::KEY_DELETE;
		case 266:
			return Key::KP_PERIOD;
		case 267:
			return Key::KP_DIVIDE;
		case 268:
			return Key::KP_MULTIPLY;
		case 269:
			return Key::KP_SUBTRACT;
		case 270:
			return Key::KP_ADD;
		case 271:
			return Key::KP_ENTER;
		case 273:
			return Key::UP;
		case 274:
			return Key::DOWN;
		case 275:
			return Key::RIGHT;
		case 276:
			return Key::LEFT;
		case 277:
			return Key::INSERT;
		case 278:
			return Key::HOME;
		case 279:
			return Key::END;
		case 280:
			return Key::PAGEUP;
		case 281:
			return Key::PAGEDOWN;
		case 300:
			return Key::NUMLOCK;
		case 301:
			return Key::CAPSLOCK;
		case 302:
			return Key::SCROLLLOCK;
		case 303:
		case 304:
			return Key::SHIFT;
		case 305:
		case 306:
			return Key::CTRL;
		case 307:
		case 308:
			return Key::ALT;
		case 309:
		case 310:
		case 311:
		case 312:
			return Key::META;
		case 316:
			return Key::PRINT;
		case 319:
			return Key::MENU;
		default:
			// The other signs of a keyboard have the same number in both.
			return p_key >= ' ' && p_key < 127 ? Key(p_key) : Key::NONE;
	}
}

#ifdef VULKAN_ENABLED
const char *COMPATIBILITY = "gl_compatibility";

// The way of drawing that the player chose, or the one that Godot itself takes for this game on a phone.
String wanted_method() {
	const String chosen = chosen_renderer();
	if (chosen != "automatic") {
		return chosen;
	}
	// Why as it is written down: a phone would get the one of phones for both.
	const ProjectSettings *project = ProjectSettings::get_singleton();
	const String made_for = project->get_setting("rendering/renderer/rendering_method");
	return made_for == COMPATIBILITY ? made_for : String(project->get_setting("rendering/renderer/rendering_method.mobile"));
}
#endif

} // namespace

void DisplayServerLibretro::register_libretro_driver() {
	register_create_function("libretro", create, get_rendering_drivers);
}

Vector<String> DisplayServerLibretro::get_rendering_drivers() {
	return { "opengl3" };
}

DisplayServer *DisplayServerLibretro::create(const String &p_rendering_driver, DisplayServerEnums::WindowMode p_mode, DisplayServerEnums::VSyncMode p_vsync_mode, uint32_t p_flags, const Vector2i *p_position, const Vector2i &p_resolution, int p_screen, LIBRETRO_WINDOW_OF_NOBODY Error &r_error) {
	r_error = OK;
	return memnew(DisplayServerLibretro(p_mode, p_resolution));
}

DisplayServerLibretro::DisplayServerLibretro(DisplayServerEnums::WindowMode p_mode, const Size2i &p_resolution) :
		window_mode(p_mode) {
	set_size(enlarged(p_resolution));
	Input::get_singleton()->set_event_dispatch_function(dispatch);
	// Why not beside the saves, where Godot has it otherwise: it is made again for each graphics chip.
	Engine::get_singleton()->set_shader_cache_path(OS::get_singleton()->get_cache_path());
#ifdef VULKAN_ENABLED
	const String method = wanted_method();
	if (method != COMPATIBILITY) {
		if (draw_with_vulkan(method)) {
			return;
		}
		stop_vulkan();
		WARN_PRINT("This device cannot draw the game with Vulkan, so it is drawn with OpenGL ES.");
	}
#endif
	draw_with_opengl();
}

DisplayServerLibretro::~DisplayServerLibretro() {
#ifdef VULKAN_ENABLED
	stop_vulkan();
#endif
}

void DisplayServerLibretro::draw_with_opengl() {
	// Why: Godot looks each function of OpenGL up with this one, and the front end knows them all.
	eglGetProcAddress = reinterpret_cast<PFNEGLGETPROCADDRESSPROC>(host.graphics.get_proc_address);
	RasterizerGLES3::make_current(false);
}

#ifdef VULKAN_ENABLED
bool DisplayServerLibretro::draw_with_vulkan(const String &p_method) {
	vulkan_window = memnew(VulkanWindowLibretro);
	if (vulkan_window->initialize() != OK || vulkan_window->open(window_size) != OK) {
		return false;
	}
	// Why before the device: it looks at both to know what it is for.
	OS_Libretro::set_renderer(p_method, "vulkan");
	rendering_device = memnew(GodotDevice);
#if GODOT_VERSION_MINOR < 3
	rendering_device->initialize(vulkan_window);
#else
	if (rendering_device->initialize(vulkan_window, DisplayServerEnums::MAIN_WINDOW_ID) != OK ||
			rendering_device->screen_create(DisplayServerEnums::MAIN_WINDOW_ID) != OK) {
		OS_Libretro::set_renderer(COMPATIBILITY, "opengl3");
		return false;
	}
#endif
	RendererCompositorRD::make_current();
	return true;
}

void DisplayServerLibretro::stop_vulkan() {
	if (rendering_device) {
#if GODOT_VERSION_MINOR < 3
		rendering_device->finalize();
#endif
		memdelete(rendering_device);
		rendering_device = nullptr;
	}
	if (vulkan_window) {
		memdelete(vulkan_window);
		vulkan_window = nullptr;
	}
}
#endif

void DisplayServerLibretro::dispatch(const Ref<InputEvent> &p_event) {
	const Callable &callback = get_singleton()->input_event;
	if (callback.is_valid()) {
		callback.call(p_event);
	}
}

void DisplayServerLibretro::set_size(const Size2i &p_size) {
	window_size = p_size.clamp(Size2i(1, 1), Size2i(LONGEST_SIDE, LONGEST_SIDE));
	announce_size(window_size.x, window_size.y);
#ifdef VULKAN_ENABLED
	if (vulkan_window) {
		vulkan_window->resize(window_size);
	}
#endif
}

void DisplayServerLibretro::window_set_size(const Size2i p_size, DisplayServerEnums::WindowID p_window) {
	const Size2i before = window_size;
	set_size(enlarged(p_size));
	if (window_size != before && rect_changed.is_valid()) {
		rect_changed.call(Rect2i(Point2i(), window_size));
	}
}

Size2i DisplayServerLibretro::screen_get_size(int p_screen) const {
	return window_size.max(SCREEN);
}

Rect2i DisplayServerLibretro::screen_get_usable_rect(int p_screen) const {
	return Rect2i(Point2i(), screen_get_size(p_screen));
}

float DisplayServerLibretro::screen_get_refresh_rate(int p_screen) const {
	return host.refresh_rate;
}

Vector<DisplayServerEnums::WindowID> DisplayServerLibretro::get_window_list() const {
	return { DisplayServerEnums::MAIN_WINDOW_ID };
}

void DisplayServerLibretro::press_key(bool p_is_down, unsigned p_key, char32_t p_character) {
	const Key key = key_of(p_key);
	const bool is_text = p_character >= ' ' && p_character != 127;
	if (key == Key::NONE && !is_text) {
		return;
	}
	Ref<InputEventKey> event;
	event.instantiate();
	event->set_window_id(DisplayServerEnums::MAIN_WINDOW_ID);
	event->set_pressed(p_is_down);
	event->set_echo(p_is_down && held_keys.has(p_key));
	event->set_keycode(key);
	event->set_physical_keycode(key);
	event->set_key_label(key);
	event->set_unicode(p_is_down && is_text ? p_character : 0);
	if (p_is_down && p_key) {
		held_keys.insert(p_key);
	} else {
		held_keys.erase(p_key);
	}
	const Input *input = Input::get_singleton();
	event->set_shift_pressed(key != Key::SHIFT && input->is_key_pressed(Key::SHIFT));
	event->set_ctrl_pressed(key != Key::CTRL && input->is_key_pressed(Key::CTRL));
	event->set_alt_pressed(key != Key::ALT && input->is_key_pressed(Key::ALT));
	Input::get_singleton()->parse_input_event(event);
}

void DisplayServerLibretro::read_mouse() {
	const Point2 position = Point2(host.pointer(POINTER_X), host.pointer(POINTER_Y)) * window_size;
	const FingerLook::Look look = finger_look.follow(OS::get_singleton()->get_ticks_msec(), host.fingers(), position.x, position.y, window_size.y);
	read_touches(position);
	if (is_captured() && look.is_by_finger) {
		move_mouse(position, Point2(look.x, look.y));
		read_mouse_button(MouseButton::LEFT, look.is_left_held);
		read_mouse_button(MouseButton::RIGHT, look.is_right_held);
		return;
	}
	if (!is_captured()) {
		finger_look.forget();
	}
	if (touches.is_touched()) {
		// Godot makes a mouse of the first finger itself.
		mouse_position = position;
		read_mouse_button(MouseButton::LEFT, false);
		read_mouse_button(MouseButton::RIGHT, false);
		return;
	}
	move_mouse(position, position - mouse_position);
	read_mouse_button(MouseButton::LEFT, host.is_left_pressed());
	read_mouse_button(MouseButton::RIGHT, host.input(DEVICE_MOUSE, 0, MOUSE_RIGHT));
}

void DisplayServerLibretro::read_touches(const Point2 &p_position) {
	Touch there[TOUCHES];
	host.read_touches(window_size.x, window_size.y, there);
	const bool is_first = !touches.is_touched() && there[0].landing;
	if (is_first && !is_captured() && Input::get_singleton()->is_emulating_mouse_from_touch()) {
		// Why: a game for a mouse may look at what is under it before it is pressed.
		move_mouse(p_position, p_position - mouse_position);
	}
	touches.follow(OS::get_singleton()->get_ticks_msec(), there, is_captured(), window_size.y, [this](const Touches::Change &p_change) { tell_touch(p_change); });
}

void DisplayServerLibretro::tell_touch(const Touches::Change &p_change) {
	const Point2 position(p_change.x, p_change.y);
	if (p_change.kind == Touches::Kind::DRAWN) {
		const Vector2 way(p_change.way_x, p_change.way_y);
		Ref<InputEventScreenDrag> drag;
		drag.instantiate();
		drag->set_window_id(DisplayServerEnums::MAIN_WINDOW_ID);
		drag->set_index(p_change.finger);
		drag->set_position(position);
		drag->set_relative(way);
#if GODOT_VERSION_MINOR >= 3
		drag->set_relative_screen_position(way);
#endif
		drag->set_pressure(1);
		Input::get_singleton()->parse_input_event(drag);
		return;
	}
	Ref<InputEventScreenTouch> touch;
	touch.instantiate();
	touch->set_window_id(DisplayServerEnums::MAIN_WINDOW_ID);
	touch->set_index(p_change.finger);
	touch->set_position(position);
	touch->set_pressed(p_change.kind == Touches::Kind::DOWN);
	touch->set_double_tap(p_change.is_double);
	Input::get_singleton()->parse_input_event(touch);
}

bool DisplayServerLibretro::is_captured() const {
	return mouse_mode == DisplayServerEnums::MOUSE_MODE_CAPTURED;
}

void DisplayServerLibretro::move_mouse(const Point2 &p_position, const Point2 &p_way) {
	mouse_position = p_position;
	if (p_way == Point2()) {
		return;
	}
	// As on a computer, where a captured mouse stays in the middle.
	const Point2 shown = is_captured() ? Point2(window_size / 2) : p_position;
	Ref<InputEventMouseMotion> event;
	event.instantiate();
	event->set_window_id(DisplayServerEnums::MAIN_WINDOW_ID);
	event->set_position(shown);
	event->set_global_position(shown);
	event->set_relative(p_way);
	event->set_velocity(Input::get_singleton()->get_last_mouse_velocity());
#if GODOT_VERSION_MINOR >= 3
	event->set_relative_screen_position(p_way);
	event->set_screen_velocity(event->get_velocity());
#endif
	event->set_button_mask(mouse_buttons);
	event->set_pressure(mouse_buttons.has_flag(MouseButtonMask::LEFT) ? 1 : 0);
	Input::get_singleton()->parse_input_event(event);
}

void DisplayServerLibretro::read_mouse_button(MouseButton p_button, bool p_is_down) {
	const MouseButtonMask flag = mouse_button_to_mask(p_button);
	if (mouse_buttons.has_flag(flag) == p_is_down) {
		return;
	}
	if (p_is_down) {
		mouse_buttons.set_flag(flag);
	} else {
		mouse_buttons.clear_flag(flag);
	}
	Ref<InputEventMouseButton> event;
	event.instantiate();
	event->set_window_id(DisplayServerEnums::MAIN_WINDOW_ID);
	event->set_position(mouse_position);
	event->set_global_position(mouse_position);
	event->set_button_index(p_button);
	event->set_button_mask(mouse_buttons);
	event->set_pressed(p_is_down);
	if (p_is_down) {
		const uint64_t now = OS::get_singleton()->get_ticks_msec();
		const bool is_double = p_button == last_click.button && now - last_click.at_ms < DOUBLE_CLICK_MS &&
				mouse_position.distance_to(last_click.position) < DOUBLE_CLICK_DISTANCE;
		event->set_double_click(is_double);
		// Why without a button after a double one: a third click is a new first one.
		last_click = { is_double ? MouseButton::NONE : p_button, now, mouse_position };
	}
	Input::get_singleton()->parse_input_event(event);
}

void DisplayServerLibretro::read_gamepad() {
	Input *input = Input::get_singleton();
	// Why not from the start: many games show the buttons of a gamepad, and take no mouse, as soon as there is one.
	if (!has_gamepad) {
		if (!host.is_gamepad_used()) {
			return;
		}
		has_gamepad = true;
		input->joy_connection_changed(0, true, "Gamepad");
	}
	for (unsigned button = 0; button < std::size(GAMEPAD); button++) {
		if (GAMEPAD[button] != JoyButton::INVALID) {
			input->joy_button(0, GAMEPAD[button], host.input(DEVICE_JOYPAD, 0, button));
		}
	}
	input->joy_axis(0, JoyAxis::LEFT_X, host.axis(ANALOG_LEFT, ANALOG_X));
	input->joy_axis(0, JoyAxis::LEFT_Y, host.axis(ANALOG_LEFT, ANALOG_Y));
	input->joy_axis(0, JoyAxis::RIGHT_X, host.axis(ANALOG_RIGHT, ANALOG_X));
	input->joy_axis(0, JoyAxis::RIGHT_Y, host.axis(ANALOG_RIGHT, ANALOG_Y));
	input->joy_axis(0, JoyAxis::TRIGGER_LEFT, host.trigger(JOYPAD_L2));
	input->joy_axis(0, JoyAxis::TRIGGER_RIGHT, host.trigger(JOYPAD_R2));
}

void DisplayServerLibretro::process_events() {
	GLES3::TextureStorage::system_fbo = host.graphics.get_current_framebuffer();
	read_mouse();
	read_gamepad();
	Input::get_singleton()->flush_buffered_events();
}

void DisplayServerLibretro::ask_to_close() {
	if (window_event.is_valid()) {
		window_event.call(int(DisplayServerEnums::WINDOW_EVENT_CLOSE_REQUEST));
	}
}

void DisplayServerLibretro::show() {
#ifdef VULKAN_ENABLED
	if (vulkan_window) {
		const std::optional<Size2i> drawn = draw_finished();
		const Size2i size = drawn.value_or(Size2i());
		host.video(drawn ? DRAWN_BY_CHIP : nullptr, size.x, size.y, 0);
		return;
	}
#endif
	// Why without rows: a game that shows the same again is not drawn again.
	host.video(std::exchange(has_drawn, false) ? DRAWN_BY_CHIP : nullptr, window_size.x, window_size.y, 0);
}
