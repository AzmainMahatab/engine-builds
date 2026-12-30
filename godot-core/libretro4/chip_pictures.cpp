#include "chip_pictures.h"

#ifdef VULKAN_ENABLED

#include "libretro_host.h"

#include <cstdio>
#include <cstring>

namespace {

// What this file uses of OpenGL ES 3, of `GL_EXT_memory_object` and of `GL_EXT_memory_object_fd`.
// Why not the headers of Godot: their functions are only there when Godot itself draws with OpenGL ES.
constexpr unsigned EXTENSIONS = 0x1F03;
constexpr unsigned EXTENSION_COUNT = 0x821D;
constexpr unsigned TEXTURE_2D = 0x0DE1;
constexpr unsigned RGBA8 = 0x8058;
constexpr unsigned READ_FRAMEBUFFER = 0x8CA8;
constexpr unsigned DRAW_FRAMEBUFFER = 0x8CA9;
constexpr unsigned COLOR_ATTACHMENT = 0x8CE0;
constexpr unsigned FRAMEBUFFER_COMPLETE = 0x8CD5;
constexpr unsigned COLOR_BUFFER = 0x4000;
constexpr unsigned NEAREST = 0x2600;
constexpr unsigned SCISSOR_TEST = 0x0C11;
constexpr unsigned COMMANDS_COMPLETE = 0x9117;
constexpr unsigned FLUSH_COMMANDS = 1;
constexpr unsigned DEDICATED_MEMORY = 0x9581;
constexpr unsigned OPAQUE_FILE = 0x9586;
constexpr const char *MEMORY_OF_OTHERS = "GL_EXT_memory_object_fd";

struct OpenGl {
	unsigned (*get_error)();
	void (*get_integer)(unsigned, int *);
	const unsigned char *(*get_string)(unsigned, unsigned);
	void (*make_textures)(int, unsigned *);
	void (*delete_textures)(int, const unsigned *);
	void (*bind_texture)(unsigned, unsigned);
	void (*make_frames)(int, unsigned *);
	void (*delete_frames)(int, const unsigned *);
	void (*bind_frame)(unsigned, unsigned);
	void (*texture_for_frame)(unsigned, unsigned, unsigned, unsigned, int);
	unsigned (*state_of_frame)(unsigned);
	void (*disable)(unsigned);
	void (*color_mask)(unsigned char, unsigned char, unsigned char, unsigned char);
	void (*blit)(int, int, int, int, int, int, int, int, unsigned, unsigned);
	void *(*fence)(unsigned, unsigned);
	unsigned (*wait_for_fence)(void *, unsigned, uint64_t);
	void (*delete_fence)(void *);
	void (*make_memories)(int, unsigned *);
	void (*delete_memories)(int, const unsigned *);
	void (*set_memory)(unsigned, unsigned, const int *);
	void (*import_file)(unsigned, uint64_t, unsigned, int);
	void (*store_in_memory)(unsigned, int, unsigned, int, int, unsigned, uint64_t);
	bool is_complete = true;

	template <typename F>
	void look_up(F &r_function, const char *p_name) {
		r_function = reinterpret_cast<F>(libretro::host.graphics.get_proc_address(p_name));
		is_complete = is_complete && r_function;
	}

	OpenGl() {
		look_up(get_error, "glGetError");
		look_up(get_integer, "glGetIntegerv");
		look_up(get_string, "glGetStringi");
		look_up(make_textures, "glGenTextures");
		look_up(delete_textures, "glDeleteTextures");
		look_up(bind_texture, "glBindTexture");
		look_up(make_frames, "glGenFramebuffers");
		look_up(delete_frames, "glDeleteFramebuffers");
		look_up(bind_frame, "glBindFramebuffer");
		look_up(texture_for_frame, "glFramebufferTexture2D");
		look_up(state_of_frame, "glCheckFramebufferStatus");
		look_up(disable, "glDisable");
		look_up(color_mask, "glColorMask");
		look_up(blit, "glBlitFramebuffer");
		look_up(fence, "glFenceSync");
		look_up(wait_for_fence, "glClientWaitSync");
		look_up(delete_fence, "glDeleteSync");
		look_up(make_memories, "glCreateMemoryObjectsEXT");
		look_up(delete_memories, "glDeleteMemoryObjectsEXT");
		look_up(set_memory, "glMemoryObjectParameterivEXT");
		look_up(import_file, "glImportMemoryFdEXT");
		look_up(store_in_memory, "glTexStorageMem2DEXT");
	}

	// Why asked beside the functions: some systems find a function for every name.
	bool has(const char *p_extension) const {
		int count = 0;
		get_integer(EXTENSION_COUNT, &count);
		for (int i = 0; i < count; i++) {
			const unsigned char *name = get_string(EXTENSIONS, unsigned(i));
			if (name && std::strcmp(reinterpret_cast<const char *>(name), p_extension) == 0) {
				return true;
			}
		}
		return false;
	}
};

const OpenGl &gl() {
	static const OpenGl &found = *new OpenGl;
	return found;
}

} // namespace

bool libretro::can_take_chip_memory() {
	static const bool can = host.graphics.get_proc_address && gl().is_complete && gl().has(MEMORY_OF_OTHERS);
	return can;
}

bool libretro::take_chip_memory(const ChipMemory &p_memory, uint32_t p_width, uint32_t p_height, ChipPicture &r_picture) {
	// What others have left there says nothing of this.
	while (gl().get_error()) {
	}
	const int yes = 1;
	gl().make_memories(1, &r_picture.memory);
	gl().set_memory(r_picture.memory, DEDICATED_MEMORY, &yes);
	gl().import_file(r_picture.memory, p_memory.bytes, OPAQUE_FILE, p_memory.file);
	gl().make_textures(1, &r_picture.texture);
	gl().bind_texture(TEXTURE_2D, r_picture.texture);
	gl().store_in_memory(TEXTURE_2D, 1, RGBA8, int(p_width), int(p_height), r_picture.memory, 0);
	gl().bind_texture(TEXTURE_2D, 0);
	gl().make_frames(1, &r_picture.frame);
	gl().bind_frame(READ_FRAMEBUFFER, r_picture.frame);
	gl().texture_for_frame(READ_FRAMEBUFFER, COLOR_ATTACHMENT, TEXTURE_2D, r_picture.texture, 0);
	const unsigned state = gl().state_of_frame(READ_FRAMEBUFFER);
	gl().bind_frame(READ_FRAMEBUFFER, 0);
	const unsigned error = gl().get_error();
	if (error || state != FRAMEBUFFER_COMPLETE) {
		std::fprintf(stderr, "OpenGL ES does not take the pictures of Vulkan (%#x, %#x)\n", error, state);
		give_back(r_picture);
		return false;
	}
	return true;
}

void libretro::draw_into_canvas(ChipPicture &r_picture, uint32_t p_width, uint32_t p_height) {
	const int width = int(p_width);
	const int height = int(p_height);
	gl().disable(SCISSOR_TEST);
	gl().color_mask(1, 1, 1, 1);
	gl().bind_frame(READ_FRAMEBUFFER, r_picture.frame);
	gl().bind_frame(DRAW_FRAMEBUFFER, unsigned(host.graphics.get_current_framebuffer()));
	gl().blit(0, 0, width, height, 0, height, width, 0, COLOR_BUFFER, NEAREST);
	gl().bind_frame(READ_FRAMEBUFFER, 0);
	r_picture.reading = gl().fence(COMMANDS_COMPLETE, 0);
}

void libretro::wait_until_read(ChipPicture &r_picture) {
	if (r_picture.reading) {
		gl().wait_for_fence(r_picture.reading, FLUSH_COMMANDS, UINT64_MAX);
		gl().delete_fence(r_picture.reading);
		r_picture.reading = nullptr;
	}
}

void libretro::give_back(ChipPicture &r_picture) {
	wait_until_read(r_picture);
	gl().delete_frames(1, &r_picture.frame);
	gl().delete_textures(1, &r_picture.texture);
	gl().delete_memories(1, &r_picture.memory);
	r_picture = {};
}

#endif // VULKAN_ENABLED
