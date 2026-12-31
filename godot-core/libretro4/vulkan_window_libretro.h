#pragma once

#include "godot_version.h"

#ifdef VULKAN_ENABLED

#include <optional>

#if GODOT_VERSION_MINOR < 3
#include "drivers/vulkan/vulkan_context.h"
#else
#include "drivers/vulkan/rendering_context_driver_vulkan.h"
#endif

// Godot draws with Vulkan as for a window, and this answers in place of the window: its pictures lie in memory of the
// graphics chip that the front end lends, and each finished one is drawn into the canvas of the front end.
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
	const char *_get_platform_surface_extension() const override;

public:
	SurfaceID surface_create(const void *p_platform_data) override;
	Error open(const Size2i &p_size);
	void resize(const Size2i &p_size) { window_set_size(DisplayServerEnums::MAIN_WINDOW_ID, p_size.x, p_size.y); }
};
#endif

namespace libretro {

// Draws the oldest picture that Godot has finished into the canvas of the front end, and tells its size. Nothing, when
// there is none.
// Why it can be the picture before: the graphics chip then works on the newest one while the game goes on.
std::optional<Size2i> draw_finished();

} // namespace libretro

#endif // VULKAN_ENABLED
