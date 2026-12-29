#pragma once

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
constexpr unsigned JOYPAD_L2 = 12;
constexpr unsigned JOYPAD_R2 = 13;

constexpr unsigned SHUTDOWN = 7;
constexpr unsigned GET_SYSTEM_DIRECTORY = 9;
constexpr unsigned SET_PIXEL_FORMAT = 10;
constexpr unsigned SET_KEYBOARD_CALLBACK = 12;
constexpr unsigned SET_HW_RENDER = 14;
constexpr unsigned GET_VARIABLE = 15;
constexpr unsigned GET_SAVE_DIRECTORY = 31;
constexpr unsigned SET_SYSTEM_AV_INFO = 32;
constexpr unsigned SET_CORE_OPTIONS = 53;

constexpr int PIXELS_XRGB8888 = 1;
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

// The front end that has loaded this core.
struct Host {
	Environment environment = nullptr;
	Video video = nullptr;
	Samples samples = nullptr;
	InputPoll input_poll = nullptr;
	InputState input_state = nullptr;
	Graphics graphics = {};

	std::int16_t input(unsigned p_device, unsigned p_index, unsigned p_id) const {
		return input_state(0, p_device, p_index, p_id);
	}
};

constexpr unsigned FRAMES_PER_SECOND = 60;
constexpr unsigned SAMPLE_RATE = 48000;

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
