#pragma once

#include "godot_version.h"

#ifdef VULKAN_ENABLED

#include <cstdint>

// Pictures that Vulkan draws and OpenGL ES reads, in memory of the graphics chip that both have. With them a finished
// picture reaches the canvas of the front end without the processor.
// Why OpenGL ES at all, when Godot draws with Vulkan: the front end opens it for every game, and takes what lies there.
//
// Everything here belongs to the thread that runs the core, on which the front end has its context.
namespace libretro {

// The way to the memory of a picture, as Vulkan gives it away.
struct ChipMemory {
	int file = -1; // Whoever takes the memory has the file from then on.
	uint64_t bytes = 0;
};

// One picture as OpenGL ES sees it.
struct ChipPicture {
	unsigned memory = 0;
	unsigned texture = 0;
	unsigned frame = 0;
	void *reading = nullptr; // Until the chip has read it.
};

// Whether the driver takes memory of others at all.
bool can_take_chip_memory();

// Nothing, with a word in the log, when the driver refuses. The memory was made for a picture of this size, with a byte
// each for red, green, blue and opacity.
bool take_chip_memory(const ChipMemory &p_memory, uint32_t p_width, uint32_t p_height, ChipPicture &r_picture);

// Draws it into the canvas of the front end, whose lowest row comes first.
void draw_into_canvas(ChipPicture &r_picture, uint32_t p_width, uint32_t p_height);

// Returns when the chip needs the picture no more, which mostly is so already.
void wait_until_read(ChipPicture &r_picture);

void give_back(ChipPicture &r_picture);

} // namespace libretro

#endif // VULKAN_ENABLED
