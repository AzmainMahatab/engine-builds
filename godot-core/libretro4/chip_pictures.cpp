#include "chip_pictures.h"

#ifdef VULKAN_ENABLED

#include "libretro_host.h"

#include <cstdio>
#include <string>

namespace {

// What this file uses of OpenGL ES 3, of `GL_OES_EGL_image`, and of EGL.
// Why not the headers of Godot: their functions are only there when Godot itself draws with OpenGL ES.
constexpr unsigned TEXTURE_2D = 0x0DE1;
constexpr unsigned READ_FRAMEBUFFER = 0x8CA8;
constexpr unsigned DRAW_FRAMEBUFFER = 0x8CA9;
constexpr unsigned COLOR_ATTACHMENT = 0x8CE0;
constexpr unsigned FRAMEBUFFER_COMPLETE = 0x8CD5;
constexpr unsigned COLOR_BUFFER = 0x4000;
constexpr unsigned NEAREST = 0x2600;
constexpr unsigned SCISSOR_TEST = 0x0C11;
constexpr unsigned COMMANDS_COMPLETE = 0x9117;
constexpr unsigned FLUSH_COMMANDS = 1;

constexpr int EGL_EXTENSION_NAMES = 0x3055;
constexpr unsigned NATIVE_BUFFER = 0x3140;
constexpr int IMAGE_PRESERVED = 0x30D2;
constexpr int END_OF_LIST = 0x3038;
constexpr const char *MEMORY_OF_ANDROID = "EGL_ANDROID_image_native_buffer";

struct OpenGl {
	unsigned (*get_error)();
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
	void (*image_as_texture)(unsigned, void *);
	void *(*current_display)();
	const char *(*about_display)(void *, int);
	void *(*client_buffer)(const AHardwareBuffer *);
	void *(*make_image)(void *, void *, unsigned, void *, const int *);
	unsigned (*destroy_image)(void *, void *);
	bool is_complete = true;

	template <typename F>
	void look_up(F &r_function, const char *p_name) {
		r_function = reinterpret_cast<F>(libretro::host.graphics.get_proc_address(p_name));
		is_complete = is_complete && r_function;
	}

	OpenGl() {
		look_up(get_error, "glGetError");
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
		look_up(image_as_texture, "glEGLImageTargetTexture2DOES");
		look_up(current_display, "eglGetCurrentDisplay");
		look_up(about_display, "eglQueryString");
		look_up(client_buffer, "eglGetNativeClientBufferANDROID");
		look_up(make_image, "eglCreateImageKHR");
		look_up(destroy_image, "eglDestroyImageKHR");
	}

	// Why the name is asked for beside the functions: some systems find a function for every name.
	bool takes_memory_of_android() const {
		if (!is_complete) {
			return false;
		}
		const char *names = about_display(current_display(), EGL_EXTENSION_NAMES);
		return names && (" " + std::string(names) + " ").find(" " + std::string(MEMORY_OF_ANDROID) + " ") != std::string::npos;
	}
};

const OpenGl &gl() {
	static const OpenGl &found = *new OpenGl;
	return found;
}

} // namespace

bool libretro::borrow(uint32_t p_width, uint32_t p_height, ChipPicture &r_picture) {
	static const bool can_take = host.graphics.get_proc_address && gl().takes_memory_of_android();
	if (!can_take) {
		std::fprintf(stderr, "OpenGL ES takes no memory of Android here\n");
		return false;
	}
	WantedPicture wanted = { p_width, p_height, nullptr };
	if (!host.environment(LEND_PICTURE, &wanted) || !wanted.buffer) {
		std::fprintf(stderr, "the front end lends no picture of %u x %u\n", p_width, p_height);
		return false;
	}
	r_picture.memory = static_cast<AHardwareBuffer *>(wanted.buffer);
	// What others have left there says nothing of this.
	while (gl().get_error()) {
	}
	const int kept[] = { IMAGE_PRESERVED, 1, END_OF_LIST };
	r_picture.image = gl().make_image(gl().current_display(), nullptr, NATIVE_BUFFER, gl().client_buffer(r_picture.memory), kept);
	if (!r_picture.image) {
		std::fprintf(stderr, "OpenGL ES does not take the picture that the front end lends\n");
		give_back(r_picture);
		return false;
	}
	gl().make_textures(1, &r_picture.texture);
	gl().bind_texture(TEXTURE_2D, r_picture.texture);
	gl().image_as_texture(TEXTURE_2D, r_picture.image);
	gl().bind_texture(TEXTURE_2D, 0);
	gl().make_frames(1, &r_picture.frame);
	gl().bind_frame(READ_FRAMEBUFFER, r_picture.frame);
	gl().texture_for_frame(READ_FRAMEBUFFER, COLOR_ATTACHMENT, TEXTURE_2D, r_picture.texture, 0);
	const unsigned state = gl().state_of_frame(READ_FRAMEBUFFER);
	gl().bind_frame(READ_FRAMEBUFFER, 0);
	const unsigned error = gl().get_error();
	if (error || state != FRAMEBUFFER_COMPLETE) {
		std::fprintf(stderr, "OpenGL ES cannot read the picture that the front end lends (%#x, %#x)\n", error, state);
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
	if (!r_picture.memory) {
		return;
	}
	wait_until_read(r_picture);
	gl().delete_frames(1, &r_picture.frame);
	gl().delete_textures(1, &r_picture.texture);
	if (r_picture.image) {
		gl().destroy_image(gl().current_display(), r_picture.image);
	}
	if (!host.environment(TAKE_PICTURE_BACK, r_picture.memory)) {
		std::fprintf(stderr, "the front end does not know the picture that it has lent\n");
	}
	r_picture = {};
}

#endif // VULKAN_ENABLED
