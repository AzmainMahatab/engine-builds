#pragma once

#include <cstdint>

// A buffer of the graphics chip that takes the corners of one shape after the other. Godot takes a new one of 128 KiB for
// each shape that it draws, also for one of 100 bytes, and the driver has to find and clear that memory each time.
// Between `open` and `close` it is the bound buffer of its kind.
class ShapeStore {
	unsigned target;
	std::uint32_t size = 0;
	std::uint32_t used = 0;
	std::uint32_t opened = 0;
	std::uint8_t *mapped = nullptr;

public:
	explicit ShapeStore(unsigned p_target);

	// Makes room for a shape, which begins at a multiple of `p_step`.
	void open(std::uint32_t p_bytes, std::uint32_t p_step = 4);
	// Where in the buffer this now is. All of one shape together is no more than what it was opened for.
	std::uint32_t add(const void *p_data, std::uint32_t p_bytes);
	// Before the shape is drawn.
	void close();

	// All three for a shape that is of one piece.
	std::uint32_t put(const void *p_data, std::uint32_t p_bytes, std::uint32_t p_step = 4);
};
