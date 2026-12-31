#include "vulkan_window_libretro.h"

#ifdef VULKAN_ENABLED

#include "chip_pictures.h"
#include "libretro_host.h"

#include <vulkan/vulkan_android.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace {

constexpr VkFormat FORMAT = VK_FORMAT_R8G8B8A8_UNORM; // That of the memory that the front end lends.

// One that Godot draws, one that is finished, and one that OpenGL ES reads.
// Why no more: Android gives the front end only a few for all that it shows.
constexpr uint32_t PICTURES = 3;
constexpr uint32_t LONGEST_SIDE = 4096; // Every device has as much.
constexpr uint32_t TRIED_SIDE = 64;

constexpr VkExternalMemoryHandleTypeFlagBits MEMORY_OF_ANDROID = VK_EXTERNAL_MEMORY_HANDLE_TYPE_ANDROID_HARDWARE_BUFFER_BIT_ANDROID;
// What a device needs to draw into the memory of the front end, beside Vulkan 1.1.
constexpr const char *NEEDED_EXTENSIONS[] = {
	VK_ANDROID_EXTERNAL_MEMORY_ANDROID_HARDWARE_BUFFER_EXTENSION_NAME,
	VK_EXT_QUEUE_FAMILY_FOREIGN_EXTENSION_NAME,
};

constexpr VkImageSubresourceRange WHOLE = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };

struct Picture {
	VkImage image = VK_NULL_HANDLE;
	VkDeviceMemory image_memory = VK_NULL_HANDLE;
	libretro::ChipPicture on_chip;
	VkCommandBuffer commands = VK_NULL_HANDLE;
	VkFence done = VK_NULL_HANDLE; // Drawn.
	bool is_free = true;
};

struct Pictures {
	VkDevice device = VK_NULL_HANDLE;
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
	PFN_vkGetAndroidHardwareBufferPropertiesANDROID about_memory = nullptr;
	bool is_of_host = false; // Whether the front end has made the instance.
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

// Has to be asked on the thread that runs the core.
VkResult make_image(const Pictures &p_pictures, VkImageUsageFlags p_usage, Picture &r_picture) {
	if (!libretro::borrow(p_pictures.size.width, p_pictures.size.height, r_picture.on_chip)) {
		return VK_ERROR_OUT_OF_DEVICE_MEMORY;
	}
	VkAndroidHardwareBufferPropertiesANDROID lent = { VK_STRUCTURE_TYPE_ANDROID_HARDWARE_BUFFER_PROPERTIES_ANDROID };
	if (const VkResult error = vulkan.about_memory(p_pictures.device, r_picture.on_chip.memory, &lent)) {
		return error;
	}
	const VkExternalMemoryImageCreateInfo of_others = { VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO, nullptr, MEMORY_OF_ANDROID };
	VkImageCreateInfo wanted = {};
	wanted.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
	wanted.pNext = &of_others;
	wanted.imageType = VK_IMAGE_TYPE_2D;
	wanted.format = FORMAT;
	wanted.extent = { p_pictures.size.width, p_pictures.size.height, 1 };
	wanted.mipLevels = 1;
	wanted.arrayLayers = 1;
	wanted.samples = VK_SAMPLE_COUNT_1_BIT;
	wanted.tiling = VK_IMAGE_TILING_OPTIMAL;
	wanted.usage = p_usage | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
	wanted.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	if (const VkResult error = VK(vkCreateImage)(p_pictures.device, &wanted, nullptr, &r_picture.image)) {
		return error;
	}
	uint32_t kind = 0;
	while (kind < VK_MAX_MEMORY_TYPES && !(lent.memoryTypeBits >> kind & 1)) {
		kind++;
	}
	if (kind == VK_MAX_MEMORY_TYPES) {
		return VK_ERROR_INVALID_EXTERNAL_HANDLE;
	}
	const VkMemoryDedicatedAllocateInfo alone = { VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO, nullptr, r_picture.image, VK_NULL_HANDLE };
	const VkImportAndroidHardwareBufferInfoANDROID taken = { VK_STRUCTURE_TYPE_IMPORT_ANDROID_HARDWARE_BUFFER_INFO_ANDROID, &alone, r_picture.on_chip.memory };
	const VkMemoryAllocateInfo memory = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, &taken, lent.allocationSize, kind };
	if (const VkResult error = VK(vkAllocateMemory)(p_pictures.device, &memory, nullptr, &r_picture.image_memory)) {
		return error;
	}
	return VK(vkBindImageMemory)(p_pictures.device, r_picture.image, r_picture.image_memory, 0);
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
	away.dstQueueFamilyIndex = VK_QUEUE_FAMILY_FOREIGN_EXT;
	away.image = p_picture.image;
	away.subresourceRange = WHOLE;
	VK(vkCmdPipelineBarrier)(p_picture.commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, nullptr, 0, nullptr, 1, &away);
	return VK(vkEndCommandBuffer)(p_picture.commands);
}

void destroy(Pictures *p_pictures) {
	const VkDevice device = p_pictures->device;
	{
		const std::lock_guard<std::mutex> guard(queue_lock);
		vulkan.wait_for_device(device);
	}
	for (Picture &picture : p_pictures->all) {
		VK(vkDestroyFence)(device, picture.done, nullptr);
		VK(vkDestroyImage)(device, picture.image, nullptr);
		VK(vkFreeMemory)(device, picture.image_memory, nullptr);
		libretro::give_back(picture.on_chip);
	}
	VK(vkDestroyCommandPool)(device, p_pictures->pool, nullptr);
	if (shown == p_pictures) {
		shown = nullptr;
	}
	delete p_pictures;
}

VkResult fill(Pictures &r_pictures, VkImageUsageFlags p_usage) {
	r_pictures.all.resize(PICTURES);
	for (Picture &picture : r_pictures.all) {
		const VkFenceCreateInfo fence = { VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
		VkResult error = make_image(r_pictures, p_usage, picture);
		error = error ? error : VK(vkCreateFence)(r_pictures.device, &fence, nullptr, &picture.done);
		if (error) {
			return error;
		}
	}
	return VK_SUCCESS;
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
			error = record_handover(used->family, picture);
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

VKAPI_ATTR void VKAPI_CALL destroy_instance(VkInstance p_instance, const VkAllocationCallbacks *p_memory) {
	if (!vulkan.is_of_host) {
		VK(vkDestroyInstance)(p_instance, p_memory);
	}
}

VKAPI_ATTR void VKAPI_CALL destroy_surface(VkInstance, VkSurfaceKHR, const VkAllocationCallbacks *) {}

VKAPI_ATTR VkResult VKAPI_CALL surface_support(VkPhysicalDevice, uint32_t, VkSurfaceKHR, VkBool32 *r_is_supported) {
	*r_is_supported = VK_TRUE;
	return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL surface_capabilities(VkPhysicalDevice, VkSurfaceKHR, VkSurfaceCapabilitiesKHR *r_given) {
	*r_given = {};
	r_given->minImageCount = PICTURES;
	r_given->maxImageCount = PICTURES;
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
	static constexpr VkSurfaceFormatKHR KNOWN[] = { { FORMAT, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR } };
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
	VkDeviceCreateInfo wanted = *p_info;
	std::vector<const char *> extensions(wanted.ppEnabledExtensionNames, wanted.ppEnabledExtensionNames + wanted.enabledExtensionCount);
	for (const char *name : NEEDED_EXTENSIONS) {
		if (std::none_of(extensions.begin(), extensions.end(), [name](const char *p_one) { return std::strcmp(p_one, name) == 0; })) {
			extensions.push_back(name);
		}
	}
	wanted.enabledExtensionCount = uint32_t(extensions.size());
	wanted.ppEnabledExtensionNames = extensions.data();
	if (const VkResult error = vulkan.create_device(p_chip, &wanted, p_memory, r_device)) {
		return error;
	}
	vulkan.about_memory = reinterpret_cast<PFN_vkGetAndroidHardwareBufferPropertiesANDROID>(vulkan.of_device(*r_device, "vkGetAndroidHardwareBufferPropertiesANDROID"));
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
	made->size = p_info->imageExtent;
	if (const VkResult error = fill(*made, p_info->imageUsage)) {
		std::fprintf(stderr, "Vulkan has no pictures of %u x %u to draw into (%d)\n", made->size.width, made->size.height, int(error));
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
		OWN(DestroyInstance, destroy_instance),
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

PFN_vkCreateInstance create_real_instance = nullptr;

VKAPI_ATTR VkResult VKAPI_CALL create_instance(const VkInstanceCreateInfo *p_info, const VkAllocationCallbacks *p_memory, VkInstance *r_instance) {
	VkInstance given = VK_NULL_HANDLE;
	vulkan.is_of_host = libretro::host.environment(libretro::GET_VULKAN, &given) && given;
	if (vulkan.is_of_host) {
		*r_instance = given;
	} else if (const VkResult error = create_real_instance(p_info, p_memory, r_instance)) {
		return error;
	}
	answer_for_window(*r_instance);
	return VK_SUCCESS;
}

// Why not asked of the driver: that may need rights which the front end has given up. Every device has these.
VKAPI_ATTR VkResult VKAPI_CALL instance_extensions(const char *, uint32_t *r_count, VkExtensionProperties *r_extensions) {
	static constexpr VkExtensionProperties KNOWN[] = {
		{ VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_SURFACE_SPEC_VERSION },
		{ VK_KHR_ANDROID_SURFACE_EXTENSION_NAME, VK_KHR_ANDROID_SURFACE_SPEC_VERSION },
		{ VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME, VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_SPEC_VERSION },
	};
	return offer(KNOWN, r_count, r_extensions);
}

bool can_draw_for_others(VkPhysicalDevice p_chip) {
	VkPhysicalDeviceProperties about;
	VK(vkGetPhysicalDeviceProperties)(p_chip, &about);
	if (about.apiVersion < VK_API_VERSION_1_1) {
		std::fprintf(stderr, "%s has only Vulkan 1.0\n", about.deviceName);
		return false;
	}
	for (const char *name : NEEDED_EXTENSIONS) {
		if (!has_extension(p_chip, name)) {
			std::fprintf(stderr, "%s has no %s\n", about.deviceName, name);
			return false;
		}
	}
	return true;
}

// Whether what Godot draws can reach the front end. Without that the game is drawn with OpenGL ES.
// Why asked so early: Godot does not survive that its device is refused, and makes its pictures only when it draws.
bool can_show_pictures() {
	uint32_t count = 0;
	VK(vkEnumeratePhysicalDevices)(vulkan.instance, &count, nullptr);
	std::vector<VkPhysicalDevice> chips(count);
	VK(vkEnumeratePhysicalDevices)(vulkan.instance, &count, chips.data());
	if (!std::all_of(chips.begin(), chips.end(), can_draw_for_others)) {
		return false;
	}
	libretro::ChipPicture tried;
	const bool is_lent = libretro::borrow(TRIED_SIDE, TRIED_SIDE, tried);
	libretro::give_back(tried);
	return is_lent;
}

} // namespace

// Why here: it is the only question that Godot asks a platform between loading Vulkan and starting it.
const char *VulkanWindowLibretro::_get_platform_surface_extension() const {
	if (vkCreateInstance != create_instance) {
		create_real_instance = vkCreateInstance;
		vkCreateInstance = create_instance;
		vkEnumerateInstanceExtensionProperties = instance_extensions;
	}
	return VK_KHR_ANDROID_SURFACE_EXTENSION_NAME; // It has to name one, and each device has this.
}

#if GODOT_VERSION_MINOR < 3
Error VulkanWindowLibretro::open(const Size2i &p_size) {
	if (!can_show_pictures()) {
		return ERR_CANT_CREATE;
	}
	// Nothing looks into it; it only has to be something.
	const VkSurfaceKHR surface = reinterpret_cast<VkSurfaceKHR>(this);
	return _window_create(DisplayServerEnums::MAIN_WINDOW_ID, DisplayServerEnums::VSYNC_DISABLED, surface, p_size.x, p_size.y);
}
#else
Error VulkanWindowLibretro::open(const Size2i &p_size) {
	if (!can_show_pictures()) {
		return ERR_CANT_CREATE;
	}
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

std::optional<Size2i> libretro::draw_finished() {
	if (!shown) {
		return std::nullopt;
	}
	Pictures &pictures = *shown;
	if (pictures.being_read) {
		Picture &before = pictures.all[*pictures.being_read];
		libretro::wait_until_read(before.on_chip);
		before.is_free = true;
		pictures.being_read.reset();
	}
	if (pictures.finished.empty()) {
		return std::nullopt;
	}
	const uint32_t oldest = pictures.finished.front();
	const bool is_only_one = pictures.finished.size() == 1;
	if (is_only_one && !pictures.is_waited_for && VK(vkGetFenceStatus)(pictures.device, pictures.all[oldest].done) == VK_NOT_READY) {
		pictures.is_waited_for = true;
		return std::nullopt;
	}
	pictures.is_waited_for = false;
	pictures.finished.pop_front();
	if (wait_until_done(pictures, oldest) != VK_SUCCESS) {
		return std::nullopt;
	}
	Picture &picture = pictures.all[oldest];
	libretro::draw_into_canvas(picture.on_chip, pictures.size.width, pictures.size.height);
	pictures.being_read = oldest;
	return Size2i(pictures.size.width, pictures.size.height);
}

#endif // VULKAN_ENABLED
