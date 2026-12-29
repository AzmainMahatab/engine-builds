#pragma once

#include "godot_version.h"

#ifdef VULKAN_ENABLED

#include "drivers/vulkan/rendering_context_driver_vulkan.h"

// Godot draws with Vulkan as for a window, and this answers in place of the window: its pictures lie in memory of the
// graphics chip, and each finished one is copied to where the front end can read it.
// Why at the functions of Vulkan: Godot looks up those of a window by name, in one place, so nothing of it is changed.
class RenderingContextDriverVulkanLibretro : public RenderingContextDriverVulkan {
protected:
	Error _create_vulkan_instance(const VkInstanceCreateInfo *p_create_info, VkInstance *r_instance) override;

public:
	SurfaceID surface_create(const void *p_platform_data) override;
};

namespace libretro {

// A picture that Godot has finished, with rows from the top.
struct Finished {
	const void *rows = nullptr; // Nothing, when there is none.
	uint32_t width = 0;
	uint32_t height = 0;
	uint32_t pitch = 0;
};

// The rows can be read until the next call.
// Why it can be the picture before: the graphics chip then works on the newest one while the game goes on.
Finished take_finished();

} // namespace libretro

#endif // VULKAN_ENABLED
