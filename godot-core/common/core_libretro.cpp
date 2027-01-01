// Godot as a core of libretro. It plays the game in a folder, which is given itself or by any file in it, and keeps no
// states. One game for each process: Godot cannot start twice.

#include "godot_version.h"
#include "libretro_host.h"
#include "os_libretro.h"

#include "main/main.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace libretro;

namespace {

struct Size {
	unsigned width = 1280;
	unsigned height = 720;
};

enum class State {
	EMPTY,
	LOADED, // Godot starts as soon as it can draw.
	PLAYING,
	OVER,
};

// Why never destroyed: as the host.
std::string &game = *new std::string;
std::string &saves = *new std::string;
std::string &settings = *new std::string;
OS_Libretro *os = nullptr;
State state = State::EMPTY;
Size size;
Size room;
// Whether Godot has come as far as to have something to clean up.
bool is_set_up = false;

retro_system_av_info about(const Size &p_size) {
	return {
		{ p_size.width, p_size.height, MAX(p_size.width, room.width), MAX(p_size.height, room.height),
				float(p_size.width) / float(p_size.height) },
		{ double(host.frames_per_second), double(SAMPLE_RATE) },
	};
}

// A package ends with this, also one inside of a program.
bool ends_as_package(const std::filesystem::path &p_file) {
	std::ifstream file(p_file, std::ios::binary);
	char end[4] = {};
	file.seekg(-4, std::ios::end);
	return file.read(end, sizeof(end)) && std::string(end, sizeof(end)) == "GDPC";
}

// What Godot is told to play: a package, a program with one inside, or a project as it is.
std::vector<std::string> source_of(const std::filesystem::path &p_given) {
	std::error_code error;
	const bool is_folder = std::filesystem::is_directory(p_given, error);
	const std::filesystem::path folder = is_folder ? p_given : p_given.parent_path();
	const auto is_package = [](const std::filesystem::path &p_file) {
		return p_file.extension() == ".pck" || ends_as_package(p_file);
	};
	if (!is_folder && is_package(p_given)) {
		return { "--main-pack", p_given.string() };
	}
	std::vector<std::filesystem::path> files;
	for (const auto &entry : std::filesystem::directory_iterator(folder, error)) {
		if (entry.is_regular_file(error)) {
			files.push_back(entry.path());
		}
	}
	std::sort(files.begin(), files.end());
	// Why these first: a program can stand beside its package, and both can end alike.
	for (const auto &file : files) {
		if (file.extension() == ".pck") {
			return { "--main-pack", file.string() };
		}
	}
	for (const auto &file : files) {
		if (ends_as_package(file)) {
			return { "--main-pack", file.string() };
		}
	}
	if (std::filesystem::exists(folder / "project.godot", error)) {
		return { "--path", folder.string() };
	}
	return {};
}

void start_godot() {
	if (state != State::LOADED) {
		return;
	}
	state = State::OVER;
	std::vector<std::string> arguments = source_of(game);
	if (arguments.empty()) {
		std::fprintf(stderr, "there is no game of Godot in %s\n", game.c_str());
		return;
	}
	for (const std::string &argument : OS_Libretro::get_arguments()) {
		arguments.push_back(argument);
	}
	std::vector<char *> given;
	for (std::string &argument : arguments) {
		given.push_back(argument.data());
	}
	os = new OS_Libretro({ saves.c_str(), settings.c_str() });
	if (Main::setup("godot", int(given.size()), given.data()) != OK) {
		std::fprintf(stderr, "Godot could not open the game\n");
		return;
	}
	is_set_up = true;
	if (!os->begin_game()) {
		std::fprintf(stderr, "Godot could not start the game\n");
		return;
	}
	state = State::PLAYING;
}

// As many pictures as the screen shows, or as the game allows itself, which Godot would wait for by itself.
void follow_screen() {
	float refresh_rate = 0;
	const bool is_known = host.environment(GET_TARGET_REFRESH_RATE, &refresh_rate) && refresh_rate >= 1;
	host.refresh_rate = is_known ? refresh_rate : USUAL_FRAMES_PER_SECOND;
	const int limit = most_frames_per_second();
	const float wanted = limit > 0 ? MIN(host.refresh_rate, float(limit)) : host.refresh_rate;
	if (wanted == host.frames_per_second) {
		return;
	}
	host.frames_per_second = wanted;
	retro_system_av_info info = about(size);
	if (!host.environment(SET_SYSTEM_AV_INFO, &info)) {
		std::fprintf(stderr, "the front end does not take %f pictures a second\n", wanted);
	}
}

// Whether the game goes on.
bool go_on() {
	os->get_window().process_events();
	return !Main::iteration();
}

// Why here and not when the game is unloaded: Godot gives back what it has on the graphics chip.
void stop_godot() {
	if (state == State::PLAYING) {
		// Many games save when their window is closed.
		os->get_window().ask_to_close();
		go_on();
	}
	state = State::OVER;
	if (!std::exchange(is_set_up, false)) {
		return;
	}
	os->end_game();
	Main::cleanup();
}

void take_key(bool p_is_down, unsigned p_key, std::uint32_t p_character, std::uint16_t) {
	if (state == State::PLAYING) {
		os->get_window().press_key(p_is_down, p_key, p_character);
	}
}

bool folder_from_host(unsigned p_question, std::string &r_folder) {
	const char *folder = nullptr;
	if (!host.environment(p_question, &folder) || !folder) {
		return false;
	}
	r_folder = folder;
	return true;
}

constexpr const char *SYSTEM = "godot_system";
#ifdef VULKAN_ENABLED
constexpr const char *RENDERER = "godot_renderer";
#endif

void offer_options() {
	static CoreOption options[] = {
		{ SYSTEM, "Play as on",
				"On a phone, many games show their controls for touch, and Godot draws light and shadow in a simpler and faster way. It counts from the next start of the game.",
				{
						{ "phone", "A phone" },
						{ "computer", "A computer" },
				},
				"phone" },
#ifdef VULKAN_ENABLED
		{ RENDERER, "Renderer",
				"What the game is drawn with. Automatic takes what Godot takes for this game on a phone. It counts from the next start of the game.",
				{
						{ "automatic", "Automatic" },
						{ "forward_plus", "Forward+ (most effects, slowest)" },
						{ "mobile", "Mobile" },
						{ "gl_compatibility", "Compatibility (fewest effects, fastest)" },
				},
				"automatic" },
#endif
		{},
	};
	host.environment(SET_CORE_OPTIONS, options);
}

const char *chosen(const char *p_option, const char *p_usual) {
	Variable asked = { p_option, nullptr };
	return host.environment(GET_VARIABLE, &asked) && asked.value ? asked.value : p_usual;
}

} // namespace

#ifdef VULKAN_ENABLED
const char *libretro::chosen_renderer() {
	return chosen(RENDERER, "automatic");
}
#endif

void libretro::announce_size(unsigned p_width, unsigned p_height) {
	size = { p_width, p_height };
	if (p_width <= room.width && p_height <= room.height) {
		return;
	}
	room = { MAX(room.width, p_width), MAX(room.height, p_height) };
	retro_system_av_info info = about(size);
	if (!host.environment(SET_SYSTEM_AV_INFO, &info)) {
		std::fprintf(stderr, "the front end has no room for %u x %u\n", p_width, p_height);
	}
}

#define CORE extern "C" __attribute__((visibility("default")))

CORE unsigned retro_api_version() {
	return API_VERSION;
}
CORE void retro_set_environment(Environment p_given) {
	host.environment = p_given;
	offer_options();
}
CORE void retro_set_video_refresh(Video p_given) {
	host.video = p_given;
}
CORE void retro_set_audio_sample(Sample) {}
CORE void retro_set_audio_sample_batch(Samples p_given) {
	host.samples = p_given;
}
CORE void retro_set_input_poll(InputPoll p_given) {
	host.input_poll = p_given;
}
CORE void retro_set_input_state(InputState p_given) {
	host.input_state = p_given;
}
CORE void retro_set_controller_port_device(unsigned, unsigned) {}
CORE void retro_init() {}
CORE void retro_deinit() {}

CORE void retro_get_system_info(retro_system_info *r_info) {
	*r_info = { "Godot", GODOT_VERSION_NUMBER, "pck|godot|exe|x86_64", true, true };
}

CORE void retro_get_system_av_info(retro_system_av_info *r_info) {
	*r_info = about(size);
}

CORE bool retro_load_game(const retro_game_info *p_game) {
	if (state != State::EMPTY || !p_game || !p_game->path || !host.environment) {
		return false;
	}
	int format = PIXELS_XRGB8888;
	host.graphics = {};
	host.graphics.context_type = CONTEXT_OPENGL_ES_3;
	host.graphics.context_reset = start_godot;
	host.graphics.context_destroy = stop_godot;
	host.graphics.depth = true;
	host.graphics.stencil = true;
	host.graphics.bottom_left_origin = true;
	host.graphics.version_major = 3;
	if (!host.environment(SET_PIXEL_FORMAT, &format) || !host.environment(SET_HW_RENDER, &host.graphics)) {
		std::fprintf(stderr, "the front end has no OpenGL ES 3\n");
		return false;
	}
	if (!folder_from_host(GET_SAVE_DIRECTORY, saves) || !folder_from_host(GET_SYSTEM_DIRECTORY, settings)) {
		std::fprintf(stderr, "the front end has no folder for the game to write to\n");
		return false;
	}
	AudioDriverLibretro::offer();
	KeyboardCallback keyboard = { take_key };
	if (!host.environment(SET_KEYBOARD_CALLBACK, &keyboard)) {
		std::fprintf(stderr, "the front end has no keyboard\n");
	}
	// Why: else a letter would also be a button, and the game would take the player for one with a gamepad.
	host.environment(KEEP_KEYS_APART, nullptr);
	bool has_touch_screen = false;
	host.has_touch_screen = host.environment(HAS_TOUCH_SCREEN, &has_touch_screen) && has_touch_screen;
	host.is_phone = std::string_view(chosen(SYSTEM, "phone")) != "computer";
	std::error_code error;
	game = std::filesystem::absolute(p_game->path, error).string();
	if (error) {
		std::fprintf(stderr, "%s\n", error.message().c_str());
		return false;
	}
	state = State::LOADED;
	return true;
}

CORE void retro_run() {
	host.input_poll();
	if (state == State::PLAYING) {
		follow_screen();
	}
	if (state != State::PLAYING || !go_on()) {
		if (state == State::PLAYING) {
			state = State::OVER;
		}
		host.environment(SHUTDOWN, nullptr);
		return;
	}
	os->give_sound();
	os->get_window().show();
}

// For a front end that says nothing about its context before.
CORE void retro_unload_game() {
	stop_godot();
}

CORE void retro_reset() {}
CORE bool retro_load_game_special(unsigned, const retro_game_info *, std::size_t) {
	return false;
}
CORE unsigned retro_get_region() {
	return REGION_NTSC;
}
CORE std::size_t retro_serialize_size() {
	return 0;
}
CORE bool retro_serialize(void *, std::size_t) {
	return false;
}
CORE bool retro_unserialize(const void *, std::size_t) {
	return false;
}
CORE void retro_cheat_reset() {}
CORE void retro_cheat_set(unsigned, bool, const char *) {}
CORE void *retro_get_memory_data(unsigned) {
	return nullptr;
}
CORE std::size_t retro_get_memory_size(unsigned) {
	return 0;
}
