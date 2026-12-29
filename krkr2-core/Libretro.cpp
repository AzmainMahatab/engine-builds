// KrKr2 as a core of libretro. It plays the game in a folder, which is given by any file in it, and keeps no states.

#include "Host.h"

#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

#include <krkr2/BuildInfo.hpp>

#include "InputDefinitions.h"
#include "InputModifiers.h"

// What this core uses of `libretro.h`.
namespace {
    constexpr unsigned kApiVersion = 1;
    constexpr unsigned kRegionNtsc = 0;

    constexpr unsigned kDeviceJoypad = 1;
    constexpr unsigned kDeviceMouse = 2;
    constexpr unsigned kDevicePointer = 6;
    constexpr unsigned kMouseRight = 3;
    constexpr unsigned kPointerX = 0;
    constexpr unsigned kPointerY = 1;
    constexpr unsigned kPointerPressed = 2;

    constexpr unsigned kShutdown = 7;
    constexpr unsigned kGetSystemDirectory = 9;
    constexpr unsigned kSetPixelFormat = 10;
    constexpr unsigned kSetKeyboardCallback = 12;
    constexpr unsigned kSetGeometry = 37;

    constexpr int kPixelsXrgb8888 = 1;

    using Environment = bool (*)(unsigned question, void *data);
    using Video = void (*)(const void *rows, unsigned width, unsigned height,
                           std::size_t pitch);
    using Sample = void (*)(std::int16_t left, std::int16_t right);
    using Samples = std::size_t (*)(const std::int16_t *samples,
                                    std::size_t count);
    using InputPoll = void (*)();
    using InputState = std::int16_t (*)(unsigned port, unsigned device,
                                        unsigned index, unsigned id);

    struct KeyboardCallback {
        void (*callback)(bool isDown, unsigned key, std::uint32_t character,
                         std::uint16_t modifiers);
    };

    struct Geometry {
        unsigned baseWidth;
        unsigned baseHeight;
        unsigned maxWidth;
        unsigned maxHeight;
        float aspectRatio;
    };

    struct Timing {
        double framesPerSecond;
        double sampleRate;
    };
} // namespace

struct retro_system_info {
    const char *library_name;
    const char *library_version;
    const char *valid_extensions;
    bool need_fullpath;
    bool block_extract;
};

struct retro_system_av_info {
    Geometry geometry;
    Timing timing;
};

struct retro_game_info {
    const char *path;
    const void *data;
    std::size_t size;
    const char *meta;
};

namespace {
    using namespace krkr;

    Environment environment = nullptr;
    Video video = nullptr;
    Samples samples = nullptr;
    InputPoll inputPoll = nullptr;
    InputState inputState = nullptr;

    // Why never destroyed: as in the host.
    std::vector<core::Key> &pressed = *new std::vector<core::Key>;
    core::Output &shown = *new core::Output;
    bool isPlaying = false;

    // What a game draws at most, in a window that a script has made larger than usual.
    constexpr unsigned kLongestSide = 4096;

    Geometry GeometryOf(unsigned width, unsigned height) {
        return { width, height, kLongestSide, kLongestSide,
                 static_cast<float>(width) / static_cast<float>(height) };
    }

    // From the number of libretro, which is that of SDL 1, to the one of Windows.
    unsigned CodeOf(unsigned key) {
        if(key >= 'a' && key <= 'z')
            return key - 'a' + 'A';
        if(key >= '0' && key <= '9')
            return key;
        // The number pad, and the keys above.
        if(key >= 256 && key <= 265)
            return key - 256 + 0x60;
        if(key >= 282 && key <= 296)
            return key - 282 + 0x70;
        switch(key) {
            case 8: // Backspace
            case 9: // Tab
            case 13: // Enter
            case 19: // Pause
            case 27: // Escape
            case 32: // Space
                return key;
            case 39: // '
                return 0xde;
            case 44: // ,
                return 0xbc;
            case 45: // -
                return 0xbd;
            case 46: // .
                return 0xbe;
            case 47: // /
                return 0xbf;
            case 59: // ;
                return 0xba;
            case 61: // =
                return 0xbb;
            case 91: // [
                return 0xdb;
            case 92: // backslash
                return 0xdc;
            case 93: // ]
                return 0xdd;
            case 96: // `
                return 0xc0;
            case 127: // Delete
                return 0x2e;
            case 266: // The point of the number pad
                return 0x6e;
            case 267: // Its other signs
                return 0x6f;
            case 268:
                return 0x6a;
            case 269:
                return 0x6d;
            case 270:
                return 0x6b;
            case 271: // Its Enter
                return 0x0d;
            case 273: // Up
                return 0x26;
            case 274: // Down
                return 0x28;
            case 275: // Right
                return 0x27;
            case 276: // Left
                return 0x25;
            case 277: // Insert
                return 0x2d;
            case 278: // Home
                return 0x24;
            case 279: // End
                return 0x23;
            case 280: // Page up
                return 0x21;
            case 281: // Page down
                return 0x22;
            case 301: // Caps lock
                return 0x14;
            case 303:
            case 304:
                return input::key::shift;
            case 305:
            case 306:
                return input::key::control;
            case 307:
            case 308:
                return input::key::alt;
            default:
                return 0;
        }
    }

    void TakeKey(bool isDown, unsigned key, std::uint32_t character,
                 std::uint16_t) {
        // Enter and the like are no text, and the engine takes one unit of UTF-16 at a time.
        const bool isText = character >= 0x20 && character != 0x7f &&
            character < 0x10000;
        pressed.push_back(
            { CodeOf(key), isText ? static_cast<char16_t>(character) : u'\0',
              isDown });
    }

    // In the order of libretro. As the engine itself numbers those of a gamepad.
    constexpr unsigned kPad[] = {
        VK_PAD1, // the lower one
        VK_PAD4, // the left one
        VK_PAD10, // Select
        VK_PAD9, // Start
        VK_PADUP,   VK_PADDOWN, VK_PADLEFT, VK_PADRIGHT,
        VK_PAD2, // the right one
        VK_PAD5, // the upper one
        VK_PAD7,    VK_PAD8, // L and R
        VK_PAD5,    VK_PAD6, // L2 and R2
        VK_PAD10,   VK_PAD9, // the sticks
    };

    core::Input ReadInput() {
        const auto state = [](unsigned device, unsigned id) {
            return inputState(0, device, 0, id);
        };
        const auto place = [&](unsigned id) {
            return (static_cast<float>(state(kDevicePointer, id)) + 32767.0f) /
                65535.0f;
        };
        core::Input input;
        input.x = place(kPointerX);
        input.y = place(kPointerY);
        input.isLeftDown = state(kDevicePointer, kPointerPressed) != 0;
        input.isRightDown = state(kDeviceMouse, kMouseRight) != 0;
        for(unsigned button = 0; button < std::size(kPad); ++button)
            if(state(kDeviceJoypad, button))
                input.pad.push_back(kPad[button]);
        input.keys = std::exchange(pressed, {});
        return input;
    }

    // Shows what was made. Without rows the last picture still counts.
    void Show(const core::Output &made) {
        if(made.isNew &&
           (made.width != shown.width || made.height != shown.height)) {
            auto geometry = GeometryOf(made.width, made.height);
            environment(kSetGeometry, &geometry);
        }
        if(made.width && made.height)
            video(made.isNew ? made.pixels : nullptr, made.width, made.height,
                  std::size_t(made.width) * 4);
        if(!made.sound.empty())
            samples(made.sound.data(), made.sound.size() / 2);
        shown = made;
    }
} // namespace

#define CORE extern "C" __attribute__((visibility("default")))

CORE unsigned retro_api_version() { return kApiVersion; }
CORE void retro_set_environment(Environment given) { environment = given; }
CORE void retro_set_video_refresh(Video given) { video = given; }
CORE void retro_set_audio_sample(Sample) {}
CORE void retro_set_audio_sample_batch(Samples given) { samples = given; }
CORE void retro_set_input_poll(InputPoll given) { inputPoll = given; }
CORE void retro_set_input_state(InputState given) { inputState = given; }
CORE void retro_set_controller_port_device(unsigned, unsigned) {}
CORE void retro_init() {}
CORE void retro_deinit() {}

CORE void retro_get_system_info(retro_system_info *info) {
    static const std::string &version =
        *new std::string(krkr2::build::Version);
    *info = { "KrKr2", version.c_str(), "xp3|tjs", true, true };
}

CORE void retro_get_system_av_info(retro_system_av_info *info) {
    // The size of the older games. Each picture tells its own.
    const unsigned width = shown.width ? shown.width : 640;
    const unsigned height = shown.height ? shown.height : 480;
    *info = { GeometryOf(width, height),
              { double(core::kFramesPerSecond), double(core::kSampleRate) } };
}

CORE bool retro_load_game(const retro_game_info *game) {
    if(isPlaying || !game || !game->path || !environment)
        return false;
    int format = kPixelsXrgb8888;
    if(!environment(kSetPixelFormat, &format)) {
        std::fprintf(stderr, "the front end cannot show the colours\n");
        return false;
    }
    const char *system = nullptr;
    if(!environment(kGetSystemDirectory, &system) || !system) {
        std::fprintf(stderr, "the front end has no folder for the engine\n");
        return false;
    }
    KeyboardCallback keyboard{ TakeKey };
    if(!environment(kSetKeyboardCallback, &keyboard))
        std::fprintf(stderr, "the front end has no keyboard\n");

    std::error_code error;
    const auto path = std::filesystem::absolute(
        std::filesystem::u8path(game->path), error);
    if(error) {
        std::fprintf(stderr, "%s\n", error.message().c_str());
        return false;
    }
    const auto folder =
        std::filesystem::is_directory(path, error) ? path : path.parent_path();
    isPlaying = core::Start(folder.u8string(), system);
    return isPlaying;
}

CORE void retro_run() {
    inputPoll();
    core::Output made;
    const bool goesOn = isPlaying && core::GoOn(ReadInput(), made);
    if(isPlaying)
        Show(made);
    if(!goesOn) {
        isPlaying = false;
        environment(kShutdown, nullptr);
    }
}

CORE void retro_unload_game() {
    if(std::exchange(isPlaying, false))
        core::Close();
}

CORE void retro_reset() {}
CORE bool retro_load_game_special(unsigned, const retro_game_info *,
                                  std::size_t) {
    return false;
}
CORE unsigned retro_get_region() { return kRegionNtsc; }
CORE std::size_t retro_serialize_size() { return 0; }
CORE bool retro_serialize(void *, std::size_t) { return false; }
CORE bool retro_unserialize(const void *, std::size_t) { return false; }
CORE void retro_cheat_reset() {}
CORE void retro_cheat_set(unsigned, bool, const char *) {}
CORE void *retro_get_memory_data(unsigned) { return nullptr; }
CORE std::size_t retro_get_memory_size(unsigned) { return 0; }
