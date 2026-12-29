// The engine without a window, for a front end that asks for one picture after the other.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace krkr::core {
    constexpr unsigned kFramesPerSecond = 60;
    constexpr unsigned kSampleRate = 48000;

    struct Key {
        // As Windows numbers them, or 0 for one that the engine does not know.
        unsigned code;
        // What it writes, in UTF-16, or 0.
        char16_t text;
        bool isDown;
    };

    // What is held and pointed at while a picture is made.
    struct Input {
        // The place in the picture, each from 0 to 1.
        float x = 0;
        float y = 0;
        bool isLeftDown = false;
        bool isRightDown = false;
        // Buttons of the gamepad, as the engine numbers them.
        std::vector<unsigned> pad;
        // In the order in which they were pressed.
        std::vector<Key> keys;
    };

    struct Output {
        // XRGB8888 without gaps. Stays as it is until the next one.
        const std::uint32_t *pixels = nullptr;
        unsigned width = 0;
        unsigned height = 0;
        // Whether the picture is another than before.
        bool isNew = false;
        // Both channels in turn.
        std::vector<std::int16_t> sound;
    };

    // Starts the game in the folder `game`, which keeps its saves there too. Files of the engine go into `system`.
    // Returns whether the game shows something.
    bool Start(const std::string &game, const std::string &system);

    // Goes on by one picture. Returns false when the game has ended.
    bool GoOn(Input input, Output &output);

    // Closes the window as a player would, so that the game can write what it keeps.
    void Close();

    // For the parts of the engine that would ask the system.

    // Called by the mixer in each step, with both channels in turn.
    void TakeSound(const void *samples, std::size_t bytes);

    // Called instead of ending the program.
    [[noreturn]] void End();

    std::string SystemFolder();
} // namespace krkr::core
