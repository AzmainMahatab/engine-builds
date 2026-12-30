#pragma once

#include "godot_version.h"

#ifdef VULKAN_ENABLED

#if GODOT_VERSION_MINOR < 3
#include "drivers/vulkan/vulkan_context.h"
#else
#include "drivers/vulkan/rendering_context_driver_vulkan.h"
#endif

// Godot draws with Vulkan as for a window, and this answers in place of the window: its pictures lie in memory of the
// graphics chip. Each finished one is drawn into the canvas of the front end, or copied to where the front end can read
// it when the driver shares no memory between Vulkan and OpenGL ES.
// Why at the functions of Vulkan: Godot looks up those of a window by name, in one place, so nothing of it is changed.
#if GODOT_VERSION_MINOR < 3
class VulkanWindowLibretro : public VulkanContext {
protected:
	const char *_get_platform_surface_extension() const override;

public:
	Error open(const Size2i &p_size);
	void resize(const Size2i &p_size) { window_resize(DisplayServerEnums::MAIN_WINDOW_ID, p_size.x, p_size.y); }
};
#else
class VulkanWindowLibretro : public RenderingContextDriverVulkan {
protected:
	Error _create_vulkan_instance(const VkInstanceCreateInfo *p_create_info, VkInstance *r_instance) override;

public:
	SurfaceID surface_create(const void *p_platform_data) override;
	Error open(const Size2i &p_size);
	void resize(const Size2i &p_size) { window_set_size(DisplayServerEnums::MAIN_WINDOW_ID, p_size.x, p_size.y); }
};
#endif

namespace libretro {

// A picture that Godot has finished, with rows from the top.
struct Finished {
	const void *rows = nullptr; // Nothing, when there is none. `DRAWN_BY_CHIP` when it is in the canvas.
	uint32_t width = 0;
	uint32_t height = 0;
	uint32_t pitch = 0;
};

// The rows can be read until the next call.
// Why it can be the picture before: the graphics chip then works on the newest one while the game goes on.
Finished take_finished();

} // namespace libretro

#endif // VULKAN_ENABLED
