#pragma once

#include "touches.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>

// What this core uses of `libretro.h`.
namespace libretro {

constexpr unsigned API_VERSION = 1;
constexpr unsigned REGION_NTSC = 0;

constexpr unsigned DEVICE_JOYPAD = 1;
constexpr unsigned DEVICE_MOUSE = 2;
constexpr unsigned DEVICE_ANALOG = 5;
constexpr unsigned DEVICE_POINTER = 6;
constexpr unsigned MOUSE_RIGHT = 3;
constexpr unsigned ANALOG_LEFT = 0;
constexpr unsigned ANALOG_RIGHT = 1;
constexpr unsigned ANALOG_BUTTONS = 2;
constexpr unsigned ANALOG_X = 0;
constexpr unsigned ANALOG_Y = 1;
constexpr unsigned POINTER_X = 0;
constexpr unsigned POINTER_Y = 1;
constexpr unsigned POINTER_PRESSED = 2;
constexpr unsigned POINTER_COUNT = 3;
// Not of libretro: a finger's number, which it keeps while others come and go, and where it is.
constexpr unsigned TOUCH_LANDING = 4;
constexpr unsigned TOUCH_X = 5;
constexpr unsigned TOUCH_Y = 6;
constexpr unsigned JOYPAD_L2 = 12;
constexpr unsigned JOYPAD_R2 = 13;
constexpr unsigned JOYPAD_BUTTONS = 16;

constexpr unsigned SHUTDOWN = 7;
constexpr unsigned GET_SYSTEM_DIRECTORY = 9;
constexpr unsigned SET_PIXEL_FORMAT = 10;
constexpr unsigned SET_KEYBOARD_CALLBACK = 12;
constexpr unsigned SET_HW_RENDER = 14;
constexpr unsigned GET_VARIABLE = 15;
constexpr unsigned GET_SAVE_DIRECTORY = 31;
constexpr unsigned SET_AUDIO_CALLBACK = 22;
constexpr unsigned SET_SYSTEM_AV_INFO = 32;
// How many pictures a second the screen shows, as a `float`.
constexpr unsigned GET_TARGET_REFRESH_RATE = 50 | 0x10000;
constexpr unsigned SET_CORE_OPTIONS = 53;

// Not of libretro, but of the front end that this core is made for. Others answer that they do not know them.
constexpr unsigned WANT_TEXT = 0x20000 | 0x4b01;
constexpr unsigned KEEP_KEYS_APART = 0x20000 | 0x4b02;
constexpr unsigned HAS_TOUCH_SCREEN = 0x20000 | 0x4b03;
// The `VkInstance` to draw with, which stays that of the front end. All instance extensions of the device are on in it.
// Why given: the driver of a chip may need rights of Android to make one, which the front end has given up since.
constexpr unsigned GET_VULKAN = 0x20000 | 0x4b04;
// Memory of the graphics chip for a `WantedPicture`. It is told back as the `AHardwareBuffer *` itself.
// Both only on the thread that runs the core.
constexpr unsigned LEND_PICTURE = 0x20000 | 0x4b05;
constexpr unsigned TAKE_PICTURE_BACK = 0x20000 | 0x4b06;

constexpr int PIXELS_XRGB8888 = 1;
// In place of the rows of a picture that is in the canvas of the front end.
inline const void *const DRAWN_BY_CHIP = reinterpret_cast<const void *>(std::intptr_t(-1));
constexpr unsigned CONTEXT_OPENGL_ES_3 = 4;

using Environment = bool (*)(unsigned p_question, void *p_data);
using Video = void (*)(const void *p_rows, unsigned p_width, unsigned p_height, std::size_t p_pitch);
using Sample = void (*)(std::int16_t p_left, std::int16_t p_right);
using Samples = std::size_t (*)(const std::int16_t *p_samples, std::size_t p_frames);
using InputPoll = void (*)();
using InputState = std::int16_t (*)(unsigned p_port, unsigned p_device, unsigned p_index, unsigned p_id);
using Function = void (*)();

struct KeyboardCallback {
	void (*callback)(bool p_is_down, unsigned p_key, std::uint32_t p_character, std::uint16_t p_modifiers);
};

struct AudioCallback {
	void (*callback)();
	void (*set_state)(bool p_is_wanted);
};

struct Graphics {
	unsigned context_type;
	void (*context_reset)();
	std::uintptr_t (*get_current_framebuffer)();
	Function (*get_proc_address)(const char *p_name);
	bool depth;
	bool stencil;
	bool bottom_left_origin;
	unsigned version_major;
	unsigned version_minor;
	bool cache_context;
	void (*context_destroy)();
	bool debug_context;
};

struct WantedPicture {
	unsigned width;
	unsigned height;
	void *buffer; // The answer, an `AHardwareBuffer` with a byte each for red, green, blue and opacity.
};

struct Variable {
	const char *key;
	const char *value;
};

struct OptionValue {
	const char *value;
	const char *label;
};

struct CoreOption {
	const char *key;
	const char *title;
	const char *about;
	OptionValue values[128];
	const char *usual;
};

struct Geometry {
	unsigned base_width;
	unsigned base_height;
	unsigned max_width;
	unsigned max_height;
	float aspect_ratio;
};

struct Timing {
	double frames_per_second;
	double sample_rate;
};

// Until the front end says how many the screen shows, and for one that never does.
constexpr float USUAL_FRAMES_PER_SECOND = 60;

// The front end that has loaded this core.
struct Host {
	Environment environment = nullptr;
	Video video = nullptr;
	Samples samples = nullptr;
	InputPoll input_poll = nullptr;
	InputState input_state = nullptr;
	Graphics graphics = {};
	// How many pictures a second the screen shows, and how many of them the game makes.
	float refresh_rate = USUAL_FRAMES_PER_SECOND;
	float frames_per_second = USUAL_FRAMES_PER_SECOND;
	// Then it tells each finger too.
	bool has_touch_screen = false;
	// What the game is told that it runs on. The engine is the one for Android either way.
	bool is_phone = true;

	std::int16_t input(unsigned p_device, unsigned p_index, unsigned p_id) const {
		return input_state(0, p_device, p_index, p_id);
	}

	// From -1 to 1.
	float axis(unsigned p_index, unsigned p_id) const {
		return std::clamp(input(DEVICE_ANALOG, p_index, p_id) / 32767.0f, -1.0f, 1.0f);
	}

	// A front end that knows no pressure tells only whether it is held.
	float trigger(unsigned p_button) const {
		const float pressure = axis(ANALOG_BUTTONS, p_button);
		return pressure > 0 ? pressure : float(input(DEVICE_JOYPAD, 0, p_button) != 0);
	}

	// None for a mouse, and for a front end that does not tell.
	int fingers() const { return input(DEVICE_POINTER, 0, POINTER_COUNT); }

	// Why not while there are fingers: they are told as touches, and the front end says that something is pressed for one
	// picture longer, so that no short tap is lost.
	bool is_left_pressed() const {
		return input(DEVICE_POINTER, 0, POINTER_PRESSED) && !(has_touch_screen && fingers() > 0);
	}

	// A keyboard comes on the screen, or goes.
	void want_text(bool p_is_wanted) const { environment(WANT_TEXT, &p_is_wanted); }

	bool is_gamepad_used() const {
		for (unsigned button = 0; button < JOYPAD_BUTTONS; button++) {
			if (input(DEVICE_JOYPAD, 0, button)) {
				return true;
			}
		}
		for (const unsigned stick : { ANALOG_LEFT, ANALOG_RIGHT }) {
			if (input(DEVICE_ANALOG, stick, ANALOG_X) || input(DEVICE_ANALOG, stick, ANALOG_Y)) {
				return true;
			}
		}
		return false;
	}

	// From 0 to 1, as a part of the window.
	float pointer(unsigned p_id, unsigned p_finger = 0) const {
		return (input(DEVICE_POINTER, p_finger, p_id) + 32767) / 65534.0f;
	}

	void read_touches(float p_width, float p_height, Touch (&r_touches)[TOUCHES]) const {
		for (unsigned finger = 0; has_touch_screen && finger < TOUCHES; finger++) {
			Touch &touch = r_touches[finger];
			touch.landing = input(DEVICE_POINTER, finger, TOUCH_LANDING);
			touch.x = pointer(TOUCH_X, finger) * p_width;
			touch.y = pointer(TOUCH_Y, finger) * p_height;
		}
	}
};

constexpr unsigned SAMPLE_RATE = 48000;

// As long as on a computer.
constexpr std::uint64_t DOUBLE_CLICK_MS = 400;
constexpr float DOUBLE_CLICK_DISTANCE = 5;

// What Godot is told, before its own start, about where things belong.
struct Folders {
	const char *saves = nullptr;
	const char *settings = nullptr;
};

// Why never destroyed: threads of Godot can outlive the objects of this library.
inline Host &host = *new Host;

// Why a function of its own: a picture can be larger than the ones before, and then the front end has to make room.
void announce_size(unsigned p_width, unsigned p_height);

// By the name that Godot has for it, or "automatic".
const char *chosen_renderer();

} // namespace libretro

struct retro_system_info {
	const char *library_name;
	const char *library_version;
	const char *valid_extensions;
	bool need_fullpath;
	bool block_extract;
};

struct retro_system_av_info {
	libretro::Geometry geometry;
	libretro::Timing timing;
};

struct retro_game_info {
	const char *path;
	const void *data;
	std::size_t size;
	const char *meta;
};
