#pragma once

#include "godot_version.h"

#ifdef VULKAN_ENABLED

#include <cstdint>

struct AHardwareBuffer;

// Pictures that Vulkan draws and OpenGL ES reads, in memory of the graphics chip that the front end lends. With them a
// finished picture reaches the canvas of the front end without the processor.
// Why OpenGL ES at all, when Godot draws with Vulkan: the front end opens it for every game, and takes what lies there.
// Why lent: a program without rights gets no such memory from Android, but the front end has someone to ask.
//
// Everything here belongs to the thread that runs the core, on which the front end has its context and hears questions.
namespace libretro {

// One picture as OpenGL ES sees it, with a byte each for red, green, blue and opacity.
struct ChipPicture {
	AHardwareBuffer *memory = nullptr; // It stays that of the front end.
	void *image = nullptr;
	unsigned texture = 0;
	unsigned frame = 0;
	void *reading = nullptr; // Until the chip has read it.
};

// Nothing, with a word in the log, when the front end lends none or the driver refuses it.
bool borrow(uint32_t p_width, uint32_t p_height, ChipPicture &r_picture);

// Draws it into the canvas of the front end, whose lowest row comes first.
void draw_into_canvas(ChipPicture &r_picture, uint32_t p_width, uint32_t p_height);

// Returns when the chip needs the picture no more, which mostly is so already.
void wait_until_read(ChipPicture &r_picture);

// Also for one that was not borrowed.
void give_back(ChipPicture &r_picture);

} // namespace libretro

#endif // VULKAN_ENABLED
