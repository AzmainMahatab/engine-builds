#include "shape_store.h"

#include <GLES3/gl3.h>

#include <algorithm>
#include <cstring>

namespace {

// Why this much: many pictures of small shapes fit, so a new one is rarely needed. Its size matters little otherwise.
constexpr std::uint32_t USUAL_SIZE = 1024 * 1024;

} // namespace

ShapeStore::ShapeStore(unsigned p_target) :
		target(p_target) {}

void ShapeStore::open(std::uint32_t p_bytes, std::uint32_t p_step, std::uint32_t p_end) {
	close();
	used = (used + p_step - 1) / p_step * p_step;
	if (used + p_bytes > std::min(size, p_end)) {
		// The chip can still read the old one, which the driver keeps until then.
		size = std::max(size, std::max(USUAL_SIZE, p_bytes));
		glBufferData(target, size, nullptr, GL_STREAM_DRAW);
		used = 0;
	}
	if (p_bytes == 0) {
		return;
	}
	// Why without waiting for the chip: nothing that it was told to draw is in this part.
	constexpr GLbitfield HOW = GL_MAP_WRITE_BIT | GL_MAP_UNSYNCHRONIZED_BIT | GL_MAP_INVALIDATE_RANGE_BIT;
	mapped = static_cast<std::uint8_t *>(glMapBufferRange(target, used, p_bytes, HOW));
	opened = used;
}

std::uint32_t ShapeStore::add(const void *p_data, std::uint32_t p_bytes) {
	const std::uint32_t at = used;
	if (mapped) {
		std::memcpy(mapped + (at - opened), p_data, p_bytes);
	}
	used += p_bytes;
	return at;
}

void ShapeStore::close() {
	if (mapped) {
		glUnmapBuffer(target);
		mapped = nullptr;
	}
}

std::uint32_t ShapeStore::put(const void *p_data, std::uint32_t p_bytes, std::uint32_t p_step, std::uint32_t p_end) {
	open(p_bytes, p_step, p_end);
	const std::uint32_t at = add(p_data, p_bytes);
	close();
	return at;
}
