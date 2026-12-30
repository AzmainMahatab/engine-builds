#include "vulkan_window_libretro.h"

#ifdef VULKAN_ENABLED

#include "chip_pictures.h"
#include "libretro_host.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <deque>
#include <initializer_list>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

using libretro::Finished;

namespace {

// As the front end takes its pixels, and as OpenGL ES has them.
constexpr VkFormat READ_FORMAT = VK_FORMAT_B8G8R8A8_UNORM;
constexpr VkFormat SHARED_FORMAT = VK_FORMAT_R8G8B8A8_UNORM;
constexpr uint32_t PIXEL_BYTES = 4;

// One that Godot draws, one that is copied, and one that is ready.
constexpr uint32_t FEWEST_PICTURES = 3;
constexpr uint32_t MOST_PICTURES = 8;
constexpr uint32_t LONGEST_SIDE = 4096; // Every device has as much.
constexpr uint32_t TRIED_SIDE = 64;

constexpr VkExternalMemoryHandleTypeFlagBits FILE_OF_MEMORY = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT;
// Why more than Godot asks for: with these a picture was seen to arrive whole on the other side.
constexpr VkImageUsageFlags SHARED_USAGE = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
		VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;

constexpr VkImageSubresourceRange WHOLE = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };

// Where a finished picture goes.
enum class Way {
	CANVAS, // OpenGL ES reads the picture itself.
	COPY, // The processor reads a copy.
};

struct Picture {
	VkImage image = VK_NULL_HANDLE;
	VkDeviceMemory image_memory = VK_NULL_HANDLE;
	libretro::ChipPicture on_chip; // Only for the canvas, and what follows only for a copy.
	VkBuffer copy = VK_NULL_HANDLE;
	VkDeviceMemory copy_memory = VK_NULL_HANDLE;
	const void *rows = nullptr;
	VkCommandBuffer commands = VK_NULL_HANDLE;
	VkFence done = VK_NULL_HANDLE; // Drawn, and copied if it has to be.
	bool is_free = true;
};

struct Pictures {
	VkDevice device = VK_NULL_HANDLE;
	Way way = Way::COPY;
	VkExtent2D size = {};
	VkCommandPool pool = VK_NULL_HANDLE;
	std::vector<Picture> all;
	std::deque<uint32_t> finished; // The oldest first.
	std::optional<uint32_t> being_read;
	bool is_waited_for = false; // Whether the only finished one was left out the last time.
};

struct Queue {
	VkQueue queue = VK_NULL_HANDLE;
	uint32_t family = 0;
};

// What Vulkan itself has under the names that this file answers for, and what it needs beside them.
struct Vulkan {
	VkInstance instance = VK_NULL_HANDLE;
	VkPhysicalDevice chip = VK_NULL_HANDLE;
	PFN_vkGetInstanceProcAddr of_instance = nullptr;
	PFN_vkGetDeviceProcAddr of_device = nullptr;
	PFN_vkCreateDevice create_device = nullptr;
	PFN_vkGetDeviceQueue get_queue = nullptr;
	PFN_vkQueueSubmit submit = nullptr;
	PFN_vkQueueWaitIdle wait_for_queue = nullptr;
	PFN_vkDeviceWaitIdle wait_for_device = nullptr;
	VkDevice device = VK_NULL_HANDLE;
	PFN_vkGetMemoryFdKHR file_of_memory = nullptr; // Nothing, when the driver gives no memory away.
	std::optional<Way> way; // Once it was tried.
};

// Why never destroyed: threads of Godot can outlive the objects of this library.
Vulkan &vulkan = *new Vulkan;
std::vector<Queue> &queues = *new std::vector<Queue>;
// Why: Godot has locks of its own for its queues, which this file cannot take when it uses one.
std::mutex &queue_lock = *new std::mutex;
Pictures *shown = nullptr;

template <typename F>
F look_up(const char *p_name) {
	return reinterpret_cast<F>(vulkan.of_instance(vulkan.instance, p_name));
}

#define VK(m_name) look_up<PFN_##m_name>(#m_name)

template <typename T, std::size_t N>
VkResult offer(const T (&p_known)[N], uint32_t *r_count, T *r_given) {
	if (!r_given) {
		*r_count = N;
		return VK_SUCCESS;
	}
	const uint32_t given = MIN(*r_count, uint32_t(N));
	std::copy_n(p_known, given, r_given);
	*r_count = given;
	return given < N ? VK_INCOMPLETE : VK_SUCCESS;
}

// The kind of memory that has all of the first, and of the second as well if there is one.
std::optional<uint32_t> memory_kind(uint32_t p_allowed, VkMemoryPropertyFlags p_needed, VkMemoryPropertyFlags p_better) {
	VkPhysicalDeviceMemoryProperties memory;
	VK(vkGetPhysicalDeviceMemoryProperties)(vulkan.chip, &memory);
	for (const VkMemoryPropertyFlags wanted : { p_needed | p_better, p_needed }) {
		for (uint32_t kind = 0; kind < memory.memoryTypeCount; kind++) {
			if ((p_allowed >> kind & 1) && (memory.memoryTypes[kind].propertyFlags & wanted) == wanted) {
				return kind;
			}
		}
	}
	return std::nullopt;
}

VkResult allocate(VkDevice p_device, const VkMemoryRequirements &p_needed, VkMemoryPropertyFlags p_flags, VkMemoryPropertyFlags p_better, VkDeviceMemory *r_memory, const void *p_more = nullptr) {
	const std::optional<uint32_t> kind = memory_kind(p_needed.memoryTypeBits, p_flags, p_better);
	if (!kind) {
		return VK_ERROR_OUT_OF_DEVICE_MEMORY;
	}
	const VkMemoryAllocateInfo wanted = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, p_more, p_needed.size, *kind };
	return VK(vkAllocateMemory)(p_device, &wanted, nullptr, r_memory);
}

// Gives the memory of the picture to OpenGL ES.
VkResult share(const Pictures &p_pictures, VkDeviceSize p_bytes, Picture &r_picture) {
	const VkMemoryGetFdInfoKHR asked = { VK_STRUCTURE_TYPE_MEMORY_GET_FD_INFO_KHR, nullptr, r_picture.image_memory, FILE_OF_MEMORY };
	libretro::ChipMemory memory = { -1, p_bytes };
	if (const VkResult error = vulkan.file_of_memory(p_pictures.device, &asked, &memory.file)) {
		return error;
	}
	const bool is_taken = libretro::take_chip_memory(memory, p_pictures.size.width, p_pictures.size.height, r_picture.on_chip);
	return is_taken ? VK_SUCCESS : VK_ERROR_INVALID_EXTERNAL_HANDLE;
}

VkResult make_image(const Pictures &p_pictures, VkImageUsageFlags p_usage, Picture &r_picture) {
	const bool is_shared = p_pictures.way == Way::CANVAS;
	const VkExternalMemoryImageCreateInfo for_others = { VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO, nullptr, FILE_OF_MEMORY };
	VkImageCreateInfo wanted = {};
	wanted.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
	wanted.pNext = is_shared ? &for_others : nullptr;
	wanted.imageType = VK_IMAGE_TYPE_2D;
	wanted.format = is_shared ? SHARED_FORMAT : READ_FORMAT;
	wanted.extent = { p_pictures.size.width, p_pictures.size.height, 1 };
	wanted.mipLevels = 1;
	wanted.arrayLayers = 1;
	wanted.samples = VK_SAMPLE_COUNT_1_BIT;
	wanted.tiling = VK_IMAGE_TILING_OPTIMAL;
	wanted.usage = p_usage | (is_shared ? SHARED_USAGE : VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
	wanted.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	if (const VkResult error = VK(vkCreateImage)(p_pictures.device, &wanted, nullptr, &r_picture.image)) {
		return error;
	}
	VkMemoryRequirements needed;
	VK(vkGetImageMemoryRequirements)(p_pictures.device, r_picture.image, &needed);
	const VkMemoryDedicatedAllocateInfo alone = { VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO, nullptr, r_picture.image, VK_NULL_HANDLE };
	const VkExportMemoryAllocateInfo given_away = { VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO, &alone, FILE_OF_MEMORY };
	if (const VkResult error = allocate(p_pictures.device, needed, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0, &r_picture.image_memory, is_shared ? &given_away : nullptr)) {
		return error;
	}
	if (const VkResult error = VK(vkBindImageMemory)(p_pictures.device, r_picture.image, r_picture.image_memory, 0)) {
		return error;
	}
	return is_shared ? share(p_pictures, needed.size, r_picture) : VK_SUCCESS;
}

VkResult make_copy(const Pictures &p_pictures, Picture &r_picture) {
	VkBufferCreateInfo wanted = {};
	wanted.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
	wanted.size = VkDeviceSize(p_pictures.size.width) * p_pictures.size.height * PIXEL_BYTES;
	wanted.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
	if (const VkResult error = VK(vkCreateBuffer)(p_pictures.device, &wanted, nullptr, &r_picture.copy)) {
		return error;
	}
	VkMemoryRequirements needed;
	VK(vkGetBufferMemoryRequirements)(p_pictures.device, r_picture.copy, &needed);
	// Why cached: the processor reads all of it, which takes many times as long from memory that is not.
	if (const VkResult error = allocate(p_pictures.device, needed, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT, VK_MEMORY_PROPERTY_HOST_CACHED_BIT, &r_picture.copy_memory)) {
		return error;
	}
	if (const VkResult error = VK(vkBindBufferMemory)(p_pictures.device, r_picture.copy, r_picture.copy_memory, 0)) {
		return error;
	}
	void *rows = nullptr;
	const VkResult error = VK(vkMapMemory)(p_pictures.device, r_picture.copy_memory, 0, VK_WHOLE_SIZE, 0, &rows);
	r_picture.rows = rows;
	return error;
}

// What hands the picture over to OpenGL ES, once Godot has drawn it.
// Why nothing takes it back: what was in it does not matter to Godot, which begins each picture anew.
VkResult record_handover(uint32_t p_family, const Picture &p_picture) {
	const VkCommandBufferBeginInfo beginning = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
	if (const VkResult error = VK(vkBeginCommandBuffer)(p_picture.commands, &beginning)) {
		return error;
	}
	VkImageMemoryBarrier away = {};
	away.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
	away.oldLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR; // As Godot leaves it for a window.
	away.newLayout = VK_IMAGE_LAYOUT_GENERAL;
	away.srcQueueFamilyIndex = p_family;
	away.dstQueueFamilyIndex = VK_QUEUE_FAMILY_EXTERNAL;
	away.image = p_picture.image;
	away.subresourceRange = WHOLE;
	VK(vkCmdPipelineBarrier)(p_picture.commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, nullptr, 0, nullptr, 1, &away);
	return VK(vkEndCommandBuffer)(p_picture.commands);
}

// What copies the picture, once Godot has drawn it.
VkResult record_copy(const Pictures &p_pictures, const Picture &p_picture) {
	const VkCommandBufferBeginInfo beginning = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
	if (const VkResult error = VK(vkBeginCommandBuffer)(p_picture.commands, &beginning)) {
		return error;
	}
	VkImageMemoryBarrier drawn = {};
	drawn.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
	drawn.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
	drawn.oldLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR; // As Godot leaves it for a window.
	drawn.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
	drawn.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	drawn.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	drawn.image = p_picture.image;
	drawn.subresourceRange = WHOLE;
	const PFN_vkCmdPipelineBarrier wait_for = VK(vkCmdPipelineBarrier);
	wait_for(p_picture.commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &drawn);

	VkBufferImageCopy all = {};
	all.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
	all.imageExtent = { p_pictures.size.width, p_pictures.size.height, 1 };
	VK(vkCmdCopyImageToBuffer)(p_picture.commands, p_picture.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, p_picture.copy, 1, &all);

	VkMemoryBarrier copied = { VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT };
	wait_for(p_picture.commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &copied, 0, nullptr, 0, nullptr);
	return VK(vkEndCommandBuffer)(p_picture.commands);
}

void destroy(Pictures *p_pictures) {
	const VkDevice device = p_pictures->device;
	{
		const std::lock_guard<std::mutex> guard(queue_lock);
		vulkan.wait_for_device(device);
	}
	for (Picture &picture : p_pictures->all) {
		if (picture.on_chip.memory) {
			libretro::give_back(picture.on_chip);
		}
		VK(vkDestroyFence)(device, picture.done, nullptr);
		VK(vkDestroyBuffer)(device, picture.copy, nullptr);
		VK(vkFreeMemory)(device, picture.copy_memory, nullptr);
		VK(vkDestroyImage)(device, picture.image, nullptr);
		VK(vkFreeMemory)(device, picture.image_memory, nullptr);
	}
	VK(vkDestroyCommandPool)(device, p_pictures->pool, nullptr);
	if (shown == p_pictures) {
		shown = nullptr;
	}
	delete p_pictures;
}

VkResult fill(Pictures &r_pictures, uint32_t p_count, VkImageUsageFlags p_usage) {
	r_pictures.all.resize(p_count);
	for (Picture &picture : r_pictures.all) {
		const VkFenceCreateInfo fence = { VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
		VkResult error = make_image(r_pictures, p_usage, picture);
		if (!error && r_pictures.way == Way::COPY) {
			error = make_copy(r_pictures, picture);
		}
		error = error ? error : VK(vkCreateFence)(r_pictures.device, &fence, nullptr, &picture.done);
		if (error) {
			return error;
		}
	}
	return VK_SUCCESS;
}

// Whether OpenGL ES takes a picture of Vulkan, which one small picture shows.
// Why tried and not only asked for: there are drivers that name all of it and then refuse.
Way find_way() {
	if (!vulkan.file_of_memory || !libretro::can_take_chip_memory()) {
		return Way::COPY;
	}
	Pictures *tried = new Pictures;
	tried->device = vulkan.device;
	tried->way = Way::CANVAS;
	tried->size = { TRIED_SIDE, TRIED_SIDE };
	const VkResult error = fill(*tried, 1, SHARED_USAGE);
	destroy(tried);
	return error ? Way::COPY : Way::CANVAS;
}

// Has to be asked on the thread that runs the core, after Godot has made its device.
Way way() {
	if (!vulkan.way) {
		vulkan.way = find_way();
		if (*vulkan.way == Way::COPY) {
			std::fprintf(stderr, "the pictures of Vulkan go through the processor\n");
		}
	}
	return *vulkan.way;
}

// Why not before the first picture is shown: only then it is known which queue Godot does that with.
VkResult record_ends(Pictures &r_pictures, VkQueue p_queue) {
	const auto used = std::find_if(queues.begin(), queues.end(), [p_queue](const Queue &p_one) { return p_one.queue == p_queue; });
	if (used == queues.end()) {
		return VK_ERROR_INITIALIZATION_FAILED;
	}
	const VkCommandPoolCreateInfo pool = { VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr, 0, used->family };
	if (const VkResult error = VK(vkCreateCommandPool)(r_pictures.device, &pool, nullptr, &r_pictures.pool)) {
		return error;
	}
	const VkCommandBufferAllocateInfo one = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, r_pictures.pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1 };
	for (Picture &picture : r_pictures.all) {
		VkResult error = VK(vkAllocateCommandBuffers)(r_pictures.device, &one, &picture.commands);
		if (!error) {
			error = r_pictures.way == Way::CANVAS ? record_handover(used->family, picture) : record_copy(r_pictures, picture);
		}
		if (error) {
			return error;
		}
	}
	return VK_SUCCESS;
}

VkResult wait_until_done(Pictures &r_pictures, uint32_t p_index) {
	const VkFence done = r_pictures.all[p_index].done;
	if (const VkResult error = VK(vkWaitForFences)(r_pictures.device, 1, &done, VK_TRUE, UINT64_MAX)) {
		return error;
	}
	return VK(vkResetFences)(r_pictures.device, 1, &done);
}

// From here on what Godot finds under the names of Vulkan.

VKAPI_ATTR void VKAPI_CALL destroy_surface(VkInstance, VkSurfaceKHR, const VkAllocationCallbacks *) {}

VKAPI_ATTR VkResult VKAPI_CALL surface_support(VkPhysicalDevice, uint32_t, VkSurfaceKHR, VkBool32 *r_is_supported) {
	*r_is_supported = VK_TRUE;
	return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL surface_capabilities(VkPhysicalDevice, VkSurfaceKHR, VkSurfaceCapabilitiesKHR *r_given) {
	*r_given = {};
	r_given->minImageCount = FEWEST_PICTURES;
	r_given->maxImageCount = MOST_PICTURES;
	r_given->currentExtent = { UINT32_MAX, UINT32_MAX }; // As large as Godot wants it.
	r_given->minImageExtent = { 1, 1 };
	r_given->maxImageExtent = { LONGEST_SIDE, LONGEST_SIDE };
	r_given->maxImageArrayLayers = 1;
	r_given->supportedTransforms = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
	r_given->currentTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
	r_given->supportedCompositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
	r_given->supportedUsageFlags = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
	return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL surface_formats(VkPhysicalDevice, VkSurfaceKHR, uint32_t *r_count, VkSurfaceFormatKHR *r_formats) {
	const VkSurfaceFormatKHR KNOWN[] = { { way() == Way::CANVAS ? SHARED_FORMAT : READ_FORMAT, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR } };
	return offer(KNOWN, r_count, r_formats);
}

// Why all of them: the front end decides when a picture is due, so each is the same, and Godot warns about one that is missing.
VKAPI_ATTR VkResult VKAPI_CALL present_modes(VkPhysicalDevice, VkSurfaceKHR, uint32_t *r_count, VkPresentModeKHR *r_modes) {
	static constexpr VkPresentModeKHR KNOWN[] = { VK_PRESENT_MODE_IMMEDIATE_KHR, VK_PRESENT_MODE_MAILBOX_KHR, VK_PRESENT_MODE_FIFO_KHR, VK_PRESENT_MODE_FIFO_RELAXED_KHR };
	return offer(KNOWN, r_count, r_modes);
}

bool has_extension(VkPhysicalDevice p_chip, const char *p_name) {
	const PFN_vkEnumerateDeviceExtensionProperties extensions = VK(vkEnumerateDeviceExtensionProperties);
	uint32_t count = 0;
	extensions(p_chip, nullptr, &count, nullptr);
	std::vector<VkExtensionProperties> known(count);
	extensions(p_chip, nullptr, &count, known.data());
	return std::any_of(known.begin(), known.end(), [p_name](const VkExtensionProperties &p_one) { return std::strcmp(p_one.extensionName, p_name) == 0; });
}

VKAPI_ATTR VkResult VKAPI_CALL create_device(VkPhysicalDevice p_chip, const VkDeviceCreateInfo *p_info, const VkAllocationCallbacks *p_memory, VkDevice *r_device) {
	vulkan.chip = p_chip;
	queues.clear();
	vulkan.way.reset();
	vulkan.file_of_memory = nullptr;
	VkDeviceCreateInfo wanted = *p_info;
	std::vector<const char *> extensions(wanted.ppEnabledExtensionNames, wanted.ppEnabledExtensionNames + wanted.enabledExtensionCount);
	const bool gives_memory = has_extension(p_chip, VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME);
	const auto is_it = [](const char *p_name) { return std::strcmp(p_name, VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME) == 0; };
	if (gives_memory && std::none_of(extensions.begin(), extensions.end(), is_it)) {
		extensions.push_back(VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME);
		wanted.enabledExtensionCount = uint32_t(extensions.size());
		wanted.ppEnabledExtensionNames = extensions.data();
	}
	if (const VkResult error = vulkan.create_device(p_chip, &wanted, p_memory, r_device)) {
		return error;
	}
	vulkan.device = *r_device;
	if (gives_memory) {
		vulkan.file_of_memory = reinterpret_cast<PFN_vkGetMemoryFdKHR>(vulkan.of_device(*r_device, "vkGetMemoryFdKHR"));
	}
	return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL get_queue(VkDevice p_device, uint32_t p_family, uint32_t p_index, VkQueue *r_queue) {
	vulkan.get_queue(p_device, p_family, p_index, r_queue);
	uint32_t count = 0;
	const PFN_vkGetPhysicalDeviceQueueFamilyProperties families = VK(vkGetPhysicalDeviceQueueFamilyProperties);
	families(vulkan.chip, &count, nullptr);
	std::vector<VkQueueFamilyProperties> known(count);
	families(vulkan.chip, &count, known.data());
	// Why only these: with one of them Godot draws, and shows what it has drawn.
	if (known[p_family].queueFlags & VK_QUEUE_GRAPHICS_BIT) {
		queues.push_back({ *r_queue, p_family });
	}
}

VKAPI_ATTR VkResult VKAPI_CALL submit(VkQueue p_queue, uint32_t p_count, const VkSubmitInfo *p_work, VkFence p_fence) {
	const std::lock_guard<std::mutex> guard(queue_lock);
	return vulkan.submit(p_queue, p_count, p_work, p_fence);
}

VKAPI_ATTR VkResult VKAPI_CALL wait_for_queue(VkQueue p_queue) {
	const std::lock_guard<std::mutex> guard(queue_lock);
	return vulkan.wait_for_queue(p_queue);
}

VKAPI_ATTR VkResult VKAPI_CALL wait_for_device(VkDevice p_device) {
	const std::lock_guard<std::mutex> guard(queue_lock);
	return vulkan.wait_for_device(p_device);
}

Pictures *of(VkSwapchainKHR p_handle) {
	return reinterpret_cast<Pictures *>(p_handle);
}

VKAPI_ATTR VkResult VKAPI_CALL create_swapchain(VkDevice p_device, const VkSwapchainCreateInfoKHR *p_info, const VkAllocationCallbacks *, VkSwapchainKHR *r_handle) {
	if (queues.empty()) {
		return VK_ERROR_INITIALIZATION_FAILED;
	}
	Pictures *made = new Pictures;
	made->device = p_device;
	made->way = way();
	made->size = p_info->imageExtent;
	if (const VkResult error = fill(*made, CLAMP(p_info->minImageCount, FEWEST_PICTURES, MOST_PICTURES), p_info->imageUsage)) {
		destroy(made);
		return error;
	}
	shown = made;
	*r_handle = reinterpret_cast<VkSwapchainKHR>(made);
	return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL destroy_swapchain(VkDevice, VkSwapchainKHR p_handle, const VkAllocationCallbacks *) {
	if (p_handle != VK_NULL_HANDLE) {
		destroy(of(p_handle));
	}
}

VKAPI_ATTR VkResult VKAPI_CALL swapchain_images(VkDevice, VkSwapchainKHR p_handle, uint32_t *r_count, VkImage *r_images) {
	const std::vector<Picture> &all = of(p_handle)->all;
	if (!r_images) {
		*r_count = all.size();
		return VK_SUCCESS;
	}
	*r_count = MIN(*r_count, uint32_t(all.size()));
	for (uint32_t i = 0; i < *r_count; i++) {
		r_images[i] = all[i].image;
	}
	return *r_count < all.size() ? VK_INCOMPLETE : VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL acquire(VkDevice, VkSwapchainKHR p_handle, uint64_t, VkSemaphore p_semaphore, VkFence p_fence, uint32_t *r_index) {
	Pictures &pictures = *of(p_handle);
	// The front end takes none while Godot starts, so the oldest gives way.
	const bool is_any_free = std::any_of(pictures.all.begin(), pictures.all.end(), [](const Picture &p_one) { return p_one.is_free; });
	if (!is_any_free) {
		if (pictures.finished.empty()) {
			return VK_NOT_READY;
		}
		const uint32_t oldest = pictures.finished.front();
		pictures.finished.pop_front();
		if (const VkResult error = wait_until_done(pictures, oldest)) {
			return error;
		}
		pictures.all[oldest].is_free = true;
	}
	uint32_t index = 0;
	while (!pictures.all[index].is_free) {
		index++;
	}
	VkSubmitInfo nothing = { VK_STRUCTURE_TYPE_SUBMIT_INFO };
	nothing.signalSemaphoreCount = p_semaphore == VK_NULL_HANDLE ? 0 : 1;
	nothing.pSignalSemaphores = &p_semaphore;
	if (const VkResult error = submit(queues.front().queue, 1, &nothing, p_fence)) {
		return error;
	}
	pictures.all[index].is_free = false;
	*r_index = index;
	return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL present(VkQueue p_queue, const VkPresentInfoKHR *p_info) {
	const std::vector<VkPipelineStageFlags> stages(p_info->waitSemaphoreCount, VK_PIPELINE_STAGE_TRANSFER_BIT);
	VkResult last = VK_SUCCESS;
	for (uint32_t i = 0; i < p_info->swapchainCount; i++) {
		Pictures &pictures = *of(p_info->pSwapchains[i]);
		const uint32_t index = p_info->pImageIndices[i];
		VkResult error = pictures.pool == VK_NULL_HANDLE ? record_ends(pictures, p_queue) : VK_SUCCESS;
		const Picture &picture = pictures.all[index];
		VkSubmitInfo end = { VK_STRUCTURE_TYPE_SUBMIT_INFO };
		end.waitSemaphoreCount = i == 0 ? p_info->waitSemaphoreCount : 0;
		end.pWaitSemaphores = p_info->pWaitSemaphores;
		end.pWaitDstStageMask = stages.data();
		end.commandBufferCount = 1;
		end.pCommandBuffers = &picture.commands;
		error = error ? error : submit(p_queue, 1, &end, picture.done);
		if (!error) {
			pictures.finished.push_back(index);
		}
		if (p_info->pResults) {
			p_info->pResults[i] = error;
		}
		last = error ? error : last;
	}
	return last;
}

PFN_vkVoidFunction VKAPI_CALL of_instance(VkInstance p_instance, const char *p_name);
PFN_vkVoidFunction VKAPI_CALL of_device(VkDevice p_device, const char *p_name);

PFN_vkVoidFunction own(const char *p_name) {
#define OWN(m_name, m_function) { "vk" #m_name, reinterpret_cast<PFN_vkVoidFunction>(static_cast<PFN_vk##m_name>(m_function)) }
	static const std::map<std::string, PFN_vkVoidFunction> &functions = *new std::map<std::string, PFN_vkVoidFunction>{
		OWN(GetInstanceProcAddr, of_instance),
		OWN(GetDeviceProcAddr, of_device),
		OWN(DestroySurfaceKHR, destroy_surface),
		OWN(GetPhysicalDeviceSurfaceSupportKHR, surface_support),
		OWN(GetPhysicalDeviceSurfaceCapabilitiesKHR, surface_capabilities),
		OWN(GetPhysicalDeviceSurfaceFormatsKHR, surface_formats),
		OWN(GetPhysicalDeviceSurfacePresentModesKHR, present_modes),
		OWN(CreateDevice, create_device),
		OWN(GetDeviceQueue, get_queue),
		OWN(QueueSubmit, submit),
		OWN(QueueWaitIdle, wait_for_queue),
		OWN(DeviceWaitIdle, wait_for_device),
		OWN(CreateSwapchainKHR, create_swapchain),
		OWN(DestroySwapchainKHR, destroy_swapchain),
		OWN(GetSwapchainImagesKHR, swapchain_images),
		OWN(AcquireNextImageKHR, acquire),
		OWN(QueuePresentKHR, present),
	};
#undef OWN
	const auto found = functions.find(p_name);
	return found == functions.end() ? nullptr : found->second;
}

PFN_vkVoidFunction VKAPI_CALL of_instance(VkInstance p_instance, const char *p_name) {
	const PFN_vkVoidFunction function = own(p_name);
	return function ? function : vulkan.of_instance(p_instance, p_name);
}

PFN_vkVoidFunction VKAPI_CALL of_device(VkDevice p_device, const char *p_name) {
	const PFN_vkVoidFunction function = own(p_name);
	return function ? function : vulkan.of_device(p_device, p_name);
}

// Right after this Godot looks up all other functions.
void answer_for_window(VkInstance p_instance) {
	vulkan.instance = p_instance;
	vulkan.of_instance = vkGetInstanceProcAddr;
	vulkan.of_device = VK(vkGetDeviceProcAddr);
	vulkan.create_device = VK(vkCreateDevice);
	vulkan.get_queue = VK(vkGetDeviceQueue);
	vulkan.submit = VK(vkQueueSubmit);
	vulkan.wait_for_queue = VK(vkQueueWaitIdle);
	vulkan.wait_for_device = VK(vkDeviceWaitIdle);
	vkGetInstanceProcAddr = of_instance;
}

#if GODOT_VERSION_MINOR < 3
PFN_vkCreateInstance create_real_instance = nullptr;

VKAPI_ATTR VkResult VKAPI_CALL create_instance(const VkInstanceCreateInfo *p_info, const VkAllocationCallbacks *p_memory, VkInstance *r_instance) {
	const VkResult error = create_real_instance(p_info, p_memory, r_instance);
	if (!error) {
		answer_for_window(*r_instance);
	}
	return error;
}
#endif

} // namespace

#if GODOT_VERSION_MINOR < 3
// Why here: it is the only question that Godot asks a platform between loading Vulkan and starting it.
const char *VulkanWindowLibretro::_get_platform_surface_extension() const {
	if (vkCreateInstance != create_instance) {
		create_real_instance = vkCreateInstance;
		vkCreateInstance = create_instance;
	}
	return "VK_KHR_android_surface"; // It has to name one, and each device has this.
}

Error VulkanWindowLibretro::open(const Size2i &p_size) {
	// Nothing looks into it; it only has to be something.
	const VkSurfaceKHR surface = reinterpret_cast<VkSurfaceKHR>(this);
	return _window_create(DisplayServerEnums::MAIN_WINDOW_ID, DisplayServerEnums::VSYNC_DISABLED, surface, p_size.x, p_size.y);
}
#else
Error VulkanWindowLibretro::_create_vulkan_instance(const VkInstanceCreateInfo *p_create_info, VkInstance *r_instance) {
	const Error error = RenderingContextDriverVulkan::_create_vulkan_instance(p_create_info, r_instance);
	if (error == OK) {
		answer_for_window(*r_instance);
	}
	return error;
}

Error VulkanWindowLibretro::open(const Size2i &p_size) {
	const Error error = window_create(DisplayServerEnums::MAIN_WINDOW_ID, nullptr);
	if (error == OK) {
		resize(p_size);
	}
	return error;
}

RenderingContextDriver::SurfaceID VulkanWindowLibretro::surface_create(const void *p_platform_data) {
	Surface *surface = memnew(Surface);
	// Nothing looks into it; it only has to be something.
	surface->vk_surface = reinterpret_cast<VkSurfaceKHR>(surface);
	return SurfaceID(surface);
}
#endif

Finished libretro::take_finished() {
	if (!shown) {
		return {};
	}
	Pictures &pictures = *shown;
	if (pictures.being_read) {
		Picture &before = pictures.all[*pictures.being_read];
		libretro::wait_until_read(before.on_chip);
		before.is_free = true;
		pictures.being_read.reset();
	}
	if (pictures.finished.empty()) {
		return {};
	}
	const uint32_t oldest = pictures.finished.front();
	const bool is_only_one = pictures.finished.size() == 1;
	if (is_only_one && !pictures.is_waited_for && VK(vkGetFenceStatus)(pictures.device, pictures.all[oldest].done) == VK_NOT_READY) {
		pictures.is_waited_for = true;
		return {};
	}
	pictures.is_waited_for = false;
	pictures.finished.pop_front();
	if (wait_until_done(pictures, oldest) != VK_SUCCESS) {
		return {};
	}
	Picture &picture = pictures.all[oldest];
	if (pictures.way == Way::CANVAS) {
		libretro::draw_into_canvas(picture.on_chip, pictures.size.width, pictures.size.height);
		pictures.being_read = oldest;
		return { libretro::DRAWN_BY_CHIP, pictures.size.width, pictures.size.height, 0 };
	}
	const VkMappedMemoryRange all = { VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE, nullptr, picture.copy_memory, 0, VK_WHOLE_SIZE };
	if (VK(vkInvalidateMappedMemoryRanges)(pictures.device, 1, &all) != VK_SUCCESS) {
		return {};
	}
	pictures.being_read = oldest;
	return { picture.rows, pictures.size.width, pictures.size.height, pictures.size.width * PIXEL_BYTES };
}

#endif // VULKAN_ENABLED
