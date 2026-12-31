#pragma once

#include <cstdint>
#include <limits>

// A buffer of the graphics chip that takes the corners of one shape after the other. Godot takes a new one of 128 KiB for
// each shape that it draws, also for one of 100 bytes, and the driver has to find and clear that memory each time.
// Between `open` and `close` it is the bound buffer of its kind.
class ShapeStore {
	unsigned target;
	std::uint32_t usual_size;
	std::uint32_t size = 0;
	std::uint32_t used = 0;
	std::uint32_t opened = 0;
	std::uint8_t *mapped = nullptr;

public:
	// Why 1 MiB: many pictures of small shapes fit, so a new one is rarely needed.
	explicit ShapeStore(unsigned p_target, std::uint32_t p_usual_size = 1024 * 1024);

	static constexpr std::uint32_t ANYWHERE = std::numeric_limits<std::uint32_t>::max();

	// Makes room for a shape, which begins at a multiple of `p_step` and ends at `p_end` at the latest.
	void open(std::uint32_t p_bytes, std::uint32_t p_step = 4, std::uint32_t p_end = ANYWHERE);
	// Where in the buffer this now is. All of one shape together is no more than what it was opened for.
	std::uint32_t add(const void *p_data, std::uint32_t p_bytes);
	// Before the shape is drawn.
	void close();

	// All three for a shape that is of one piece.
	std::uint32_t put(const void *p_data, std::uint32_t p_bytes, std::uint32_t p_step = 4, std::uint32_t p_end = ANYWHERE);
};
