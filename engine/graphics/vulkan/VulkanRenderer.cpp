#include "graphics/vulkan/VulkanRenderer.hpp"

#define VK_USE_PLATFORM_XLIB_KHR
#include <vulkan/vulkan.h>
#include <X11/Xlib.h>

#include "core/Logger.hpp"
#include "platform/Window.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <limits>
#include <vector>

namespace Qorvexa {
namespace {

struct Vertex {
    float position[3];
    float color[3];
};

constexpr std::array<Vertex, 8> CubeVertices{{
    {{-1.0f, -1.0f, -1.0f}, {1.0f, 0.1f, 0.1f}},
    {{ 1.0f, -1.0f, -1.0f}, {1.0f, 0.6f, 0.1f}},
    {{ 1.0f,  1.0f, -1.0f}, {1.0f, 1.0f, 0.1f}},
    {{-1.0f,  1.0f, -1.0f}, {0.1f, 1.0f, 0.2f}},
    {{-1.0f, -1.0f,  1.0f}, {0.1f, 0.4f, 1.0f}},
    {{ 1.0f, -1.0f,  1.0f}, {0.7f, 0.1f, 1.0f}},
    {{ 1.0f,  1.0f,  1.0f}, {0.1f, 1.0f, 1.0f}},
    {{-1.0f,  1.0f,  1.0f}, {1.0f, 0.2f, 0.8f}}
}};

constexpr std::array<std::uint16_t, 36> CubeIndices{{
    0, 2, 1, 0, 3, 2,
    4, 5, 6, 4, 6, 7,
    0, 1, 5, 0, 5, 4,
    2, 3, 7, 2, 7, 6,
    0, 4, 7, 0, 7, 3,
    1, 2, 6, 1, 6, 5
}};

struct Mat4 {
    float value[16]{};
};

Mat4 Multiply(const Mat4& a, const Mat4& b)
{
    Mat4 result{};
    for (int column = 0; column < 4; ++column) {
        for (int row = 0; row < 4; ++row) {
            for (int index = 0; index < 4; ++index) {
                result.value[column * 4 + row] +=
                    a.value[index * 4 + row] *
                    b.value[column * 4 + index];
            }
        }
    }
    return result;
}

Mat4 RotationX(float angle)
{
    Mat4 result{};
    const float c = std::cos(angle);
    const float s = std::sin(angle);
    result.value[0] = 1.0f;
    result.value[5] = c;
    result.value[6] = s;
    result.value[9] = -s;
    result.value[10] = c;
    result.value[15] = 1.0f;
    return result;
}

Mat4 RotationY(float angle)
{
    Mat4 result{};
    const float c = std::cos(angle);
    const float s = std::sin(angle);
    result.value[0] = c;
    result.value[2] = -s;
    result.value[5] = 1.0f;
    result.value[8] = s;
    result.value[10] = c;
    result.value[15] = 1.0f;
    return result;
}

Mat4 Perspective(float aspect, float fov_degrees)
{
    constexpr float near_plane = 0.1f;
    constexpr float far_plane = 250.0f;
    constexpr float pi = 3.14159265359f;
    const float fov = std::clamp(fov_degrees, 30.0f, 110.0f) * pi / 180.0f;
    const float scale = 1.0f / std::tan(fov * 0.5f);

    Mat4 result{};
    result.value[0] = scale / std::max(aspect, 0.01f);
    result.value[5] = -scale;
    result.value[10] = far_plane / (near_plane - far_plane);
    result.value[11] = -1.0f;
    result.value[14] = (far_plane * near_plane) / (near_plane - far_plane);
    return result;
}

float Dot3(const std::array<float, 3>& a, const std::array<float, 3>& b)
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

std::array<float, 3> Normalize3(const std::array<float, 3>& v)
{
    const float length = std::sqrt(std::max(Dot3(v, v), 0.000001f));
    return {v[0] / length, v[1] / length, v[2] / length};
}

std::array<float, 3> Cross3(
    const std::array<float, 3>& a, const std::array<float, 3>& b)
{
    return {a[1] * b[2] - a[2] * b[1],
            a[2] * b[0] - a[0] * b[2],
            a[0] * b[1] - a[1] * b[0]};
}

Mat4 LookAt(
    const std::array<float, 3>& eye,
    const std::array<float, 3>& direction)
{
    const std::array<float, 3> forward = Normalize3(direction);
    const std::array<float, 3> world_up{0.0f, 1.0f, 0.0f};
    const std::array<float, 3> right = Normalize3(Cross3(forward, world_up));
    const std::array<float, 3> up = Cross3(right, forward);

    Mat4 result{};
    result.value[0] = right[0];
    result.value[1] = up[0];
    result.value[2] = -forward[0];
    result.value[4] = right[1];
    result.value[5] = up[1];
    result.value[6] = -forward[1];
    result.value[8] = right[2];
    result.value[9] = up[2];
    result.value[10] = -forward[2];
    result.value[12] = -Dot3(right, eye);
    result.value[13] = -Dot3(up, eye);
    result.value[14] = Dot3(forward, eye);
    result.value[15] = 1.0f;
    return result;
}

Mat4 Translation(float x, float y, float z)
{
    Mat4 result{};
    result.value[0] = 1.0f;
    result.value[5] = 1.0f;
    result.value[10] = 1.0f;
    result.value[12] = x;
    result.value[13] = y;
    result.value[14] = z;
    result.value[15] = 1.0f;
    return result;
}

std::vector<char> ReadBinaryFile(const char* path)
{
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        return {};
    }

    const auto size = file.tellg();
    if (size <= 0) {
        return {};
    }

    std::vector<char> data(static_cast<std::size_t>(size));
    file.seekg(0);
    file.read(data.data(), size);
    if (!file) {
        return {};
    }
    return data;
}

bool HasDeviceExtension(VkPhysicalDevice device, const char* requested)
{
    std::uint32_t count = 0;
    vkEnumerateDeviceExtensionProperties(device, nullptr, &count, nullptr);
    std::vector<VkExtensionProperties> extensions(count);
    vkEnumerateDeviceExtensionProperties(
        device, nullptr, &count, extensions.data());

    return std::any_of(
        extensions.begin(), extensions.end(),
        [requested](const VkExtensionProperties& extension) {
            return std::strcmp(extension.extensionName, requested) == 0;
        });
}

}

struct VulkanRenderer::Impl {
    struct QueueFamilies {
        std::uint32_t graphics = UINT32_MAX;
        std::uint32_t present = UINT32_MAX;

        bool Complete() const
        {
            return graphics != UINT32_MAX && present != UINT32_MAX;
        }
    };

    VkInstance instance = VK_NULL_HANDLE;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    VkPhysicalDevice physical_device = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue graphics_queue = VK_NULL_HANDLE;
    VkQueue present_queue = VK_NULL_HANDLE;

    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
    VkFormat swapchain_format = VK_FORMAT_UNDEFINED;
    VkExtent2D extent{};
    std::vector<VkImage> swapchain_images;
    std::vector<VkImageView> image_views;

    VkRenderPass render_pass = VK_NULL_HANDLE;
    VkDescriptorSetLayout descriptor_layout = VK_NULL_HANDLE;
    VkPipelineLayout pipeline_layout = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;

    VkImage depth_image = VK_NULL_HANDLE;
    VkDeviceMemory depth_memory = VK_NULL_HANDLE;
    VkImageView depth_view = VK_NULL_HANDLE;
    VkFormat depth_format = VK_FORMAT_D32_SFLOAT;

    std::vector<VkFramebuffer> framebuffers;
    VkCommandPool command_pool = VK_NULL_HANDLE;
    std::vector<VkCommandBuffer> command_buffers;

    VkBuffer vertex_buffer = VK_NULL_HANDLE;
    VkDeviceMemory vertex_memory = VK_NULL_HANDLE;
    VkBuffer index_buffer = VK_NULL_HANDLE;
    VkDeviceMemory index_memory = VK_NULL_HANDLE;

    VkSemaphore image_available = VK_NULL_HANDLE;
    VkSemaphore render_finished = VK_NULL_HANDLE;
    VkFence in_flight = VK_NULL_HANDLE;

    float rotation = 0.0f;
    float field_of_view = 75.0f;
    std::array<float, 3> camera_position{0.0f, 2.4f, 7.0f};
    float camera_yaw = 0.0f;
    float camera_pitch = -0.22f;
    std::uint32_t grid_first_index = 0;
    std::uint32_t grid_index_count = 0;
    std::uint32_t joystick_base_first_index = 0;
    std::uint32_t joystick_base_index_count = 0;
    std::uint32_t joystick_thumb_first_index = 0;
    std::uint32_t joystick_thumb_index_count = 0;
    CameraConfig camera_config{};
    Window* window = nullptr;
    bool initialized = false;

    QueueFamilies FindQueueFamilies(VkPhysicalDevice candidate)
    {
        QueueFamilies result{};
        std::uint32_t count = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(candidate, &count, nullptr);
        std::vector<VkQueueFamilyProperties> families(count);
        vkGetPhysicalDeviceQueueFamilyProperties(
            candidate, &count, families.data());

        for (std::uint32_t i = 0; i < count; ++i) {
            if ((families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0) {
                result.graphics = i;
            }

            VkBool32 supported = VK_FALSE;
            vkGetPhysicalDeviceSurfaceSupportKHR(
                candidate, i, surface, &supported);
            if (supported == VK_TRUE) {
                result.present = i;
            }
        }
        return result;
    }

    bool CreateInstance()
    {
        VkApplicationInfo application{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        application.pApplicationName = "Qorvexa";
        application.applicationVersion = VK_MAKE_VERSION(0, 5, 0);
        application.pEngineName = "Qorvexa Engine";
        application.engineVersion = VK_MAKE_VERSION(0, 5, 0);
        application.apiVersion = VK_API_VERSION_1_0;

        const std::array<const char*, 2> extensions{{
            VK_KHR_SURFACE_EXTENSION_NAME,
            VK_KHR_XLIB_SURFACE_EXTENSION_NAME
        }};

        VkInstanceCreateInfo create{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        create.pApplicationInfo = &application;
        create.enabledExtensionCount =
            static_cast<std::uint32_t>(extensions.size());
        create.ppEnabledExtensionNames = extensions.data();

        if (vkCreateInstance(&create, nullptr, &instance) != VK_SUCCESS) {
            Logger::Error("Vulkan instance creation failed.");
            return false;
        }
        Logger::Info("Vulkan instance created.");
        return true;
    }

    bool CreateSurface(Window& window)
    {
        auto* display = static_cast<Display*>(window.GetNativeDisplay());
        const auto native_window =
            static_cast<::Window>(window.GetNativeHandle());

        if (display == nullptr || native_window == 0) {
            Logger::Error("The X11 window handles are unavailable.");
            return false;
        }

        VkXlibSurfaceCreateInfoKHR create{
            VK_STRUCTURE_TYPE_XLIB_SURFACE_CREATE_INFO_KHR};
        create.dpy = display;
        create.window = native_window;

        if (vkCreateXlibSurfaceKHR(
                instance, &create, nullptr, &surface) != VK_SUCCESS) {
            Logger::Error("Vulkan could not create an Xlib presentation surface.");
            return false;
        }
        Logger::Info("Vulkan X11 surface created.");
        return true;
    }

    bool SelectPhysicalDevice()
    {
        std::uint32_t count = 0;
        vkEnumeratePhysicalDevices(instance, &count, nullptr);
        if (count == 0) {
            Logger::Error("No Vulkan-compatible GPU or software device was found.");
            return false;
        }

        std::vector<VkPhysicalDevice> devices(count);
        vkEnumeratePhysicalDevices(instance, &count, devices.data());

        for (VkPhysicalDevice candidate : devices) {
            const QueueFamilies queues = FindQueueFamilies(candidate);
            if (!queues.Complete() ||
                !HasDeviceExtension(candidate, VK_KHR_SWAPCHAIN_EXTENSION_NAME)) {
                continue;
            }

            std::uint32_t format_count = 0;
            std::uint32_t mode_count = 0;
            vkGetPhysicalDeviceSurfaceFormatsKHR(
                candidate, surface, &format_count, nullptr);
            vkGetPhysicalDeviceSurfacePresentModesKHR(
                candidate, surface, &mode_count, nullptr);

            if (format_count == 0 || mode_count == 0) {
                continue;
            }

            physical_device = candidate;
            VkPhysicalDeviceProperties properties{};
            vkGetPhysicalDeviceProperties(candidate, &properties);
            Logger::Info(
                std::string("Vulkan device: ") + properties.deviceName);
            return true;
        }

        Logger::Error("No Vulkan device supports graphics and X11 presentation.");
        return false;
    }

    bool CreateLogicalDevice()
    {
        const QueueFamilies queues = FindQueueFamilies(physical_device);
        const float priority = 1.0f;
        std::vector<VkDeviceQueueCreateInfo> queue_infos;

        const std::array<std::uint32_t, 2> indices{{
            queues.graphics, queues.present
        }};
        for (std::uint32_t family : indices) {
            const bool already_added = std::any_of(
                queue_infos.begin(), queue_infos.end(),
                [family](const VkDeviceQueueCreateInfo& info) {
                    return info.queueFamilyIndex == family;
                });
            if (already_added) {
                continue;
            }

            VkDeviceQueueCreateInfo queue{
                VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
            queue.queueFamilyIndex = family;
            queue.queueCount = 1;
            queue.pQueuePriorities = &priority;
            queue_infos.push_back(queue);
        }

        const char* extension = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
        VkPhysicalDeviceFeatures features{};
        VkDeviceCreateInfo create{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
        create.queueCreateInfoCount =
            static_cast<std::uint32_t>(queue_infos.size());
        create.pQueueCreateInfos = queue_infos.data();
        create.enabledExtensionCount = 1;
        create.ppEnabledExtensionNames = &extension;
        create.pEnabledFeatures = &features;

        if (vkCreateDevice(physical_device, &create, nullptr, &device) !=
            VK_SUCCESS) {
            Logger::Error("Vulkan logical device creation failed.");
            return false;
        }

        vkGetDeviceQueue(device, queues.graphics, 0, &graphics_queue);
        vkGetDeviceQueue(device, queues.present, 0, &present_queue);
        Logger::Info("Vulkan logical device and queues created.");
        return true;
    }

    bool CreateSwapchain(Window& window)
    {
        VkSurfaceCapabilitiesKHR capabilities{};
        vkGetPhysicalDeviceSurfaceCapabilitiesKHR(
            physical_device, surface, &capabilities);

        std::uint32_t format_count = 0;
        vkGetPhysicalDeviceSurfaceFormatsKHR(
            physical_device, surface, &format_count, nullptr);
        std::vector<VkSurfaceFormatKHR> formats(format_count);
        vkGetPhysicalDeviceSurfaceFormatsKHR(
            physical_device, surface, &format_count, formats.data());

        VkSurfaceFormatKHR chosen = formats.front();
        for (const auto& format : formats) {
            if (format.format == VK_FORMAT_B8G8R8A8_SRGB &&
                format.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
                chosen = format;
                break;
            }
        }

        std::uint32_t mode_count = 0;
        vkGetPhysicalDeviceSurfacePresentModesKHR(
            physical_device, surface, &mode_count, nullptr);
        std::vector<VkPresentModeKHR> modes(mode_count);
        vkGetPhysicalDeviceSurfacePresentModesKHR(
            physical_device, surface, &mode_count, modes.data());

        VkPresentModeKHR present_mode = VK_PRESENT_MODE_FIFO_KHR;
        if (std::find(
                modes.begin(), modes.end(),
                VK_PRESENT_MODE_MAILBOX_KHR) != modes.end()) {
            present_mode = VK_PRESENT_MODE_MAILBOX_KHR;
        }

        if (capabilities.currentExtent.width !=
            std::numeric_limits<std::uint32_t>::max()) {
            extent = capabilities.currentExtent;
        } else {
            extent.width = std::clamp(
                window.GetWidth(),
                capabilities.minImageExtent.width,
                capabilities.maxImageExtent.width);
            extent.height = std::clamp(
                window.GetHeight(),
                capabilities.minImageExtent.height,
                capabilities.maxImageExtent.height);
        }

        std::uint32_t image_count = capabilities.minImageCount + 1;
        if (capabilities.maxImageCount > 0) {
            image_count = std::min(image_count, capabilities.maxImageCount);
        }

        const QueueFamilies queues = FindQueueFamilies(physical_device);
        const std::array<std::uint32_t, 2> family_indices{{
            queues.graphics, queues.present
        }};

        VkSwapchainCreateInfoKHR create{
            VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
        create.surface = surface;
        create.minImageCount = image_count;
        create.imageFormat = chosen.format;
        create.imageColorSpace = chosen.colorSpace;
        create.imageExtent = extent;
        create.imageArrayLayers = 1;
        create.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;

        if (queues.graphics != queues.present) {
            create.imageSharingMode = VK_SHARING_MODE_CONCURRENT;
            create.queueFamilyIndexCount = 2;
            create.pQueueFamilyIndices = family_indices.data();
        } else {
            create.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
        }

        create.preTransform = capabilities.currentTransform;
        create.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
        create.presentMode = present_mode;
        create.clipped = VK_TRUE;

        if (vkCreateSwapchainKHR(device, &create, nullptr, &swapchain) !=
            VK_SUCCESS) {
            Logger::Error("Vulkan swapchain creation failed.");
            return false;
        }

        swapchain_format = chosen.format;
        vkGetSwapchainImagesKHR(device, swapchain, &image_count, nullptr);
        swapchain_images.resize(image_count);
        vkGetSwapchainImagesKHR(
            device, swapchain, &image_count, swapchain_images.data());

        image_views.resize(image_count);
        for (std::size_t i = 0; i < swapchain_images.size(); ++i) {
            VkImageViewCreateInfo view{
                VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
            view.image = swapchain_images[i];
            view.viewType = VK_IMAGE_VIEW_TYPE_2D;
            view.format = swapchain_format;
            view.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            view.subresourceRange.baseMipLevel = 0;
            view.subresourceRange.levelCount = 1;
            view.subresourceRange.baseArrayLayer = 0;
            view.subresourceRange.layerCount = 1;

            if (vkCreateImageView(
                    device, &view, nullptr, &image_views[i]) != VK_SUCCESS) {
                Logger::Error("Vulkan swapchain image-view creation failed.");
                return false;
            }
        }

        Logger::Info("Vulkan swapchain created.");
        return true;
    }

    std::uint32_t FindMemoryType(
        std::uint32_t type_filter,
        VkMemoryPropertyFlags properties)
    {
        VkPhysicalDeviceMemoryProperties memory{};
        vkGetPhysicalDeviceMemoryProperties(physical_device, &memory);

        for (std::uint32_t i = 0; i < memory.memoryTypeCount; ++i) {
            if ((type_filter & (1u << i)) != 0 &&
                (memory.memoryTypes[i].propertyFlags & properties) == properties) {
                return i;
            }
        }
        return UINT32_MAX;
    }

    bool CreateBuffer(
        VkDeviceSize size,
        VkBufferUsageFlags usage,
        const void* source,
        VkBuffer& buffer,
        VkDeviceMemory& memory)
    {
        VkBufferCreateInfo create{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        create.size = size;
        create.usage = usage;
        create.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

        if (vkCreateBuffer(device, &create, nullptr, &buffer) != VK_SUCCESS) {
            return false;
        }

        VkMemoryRequirements requirements{};
        vkGetBufferMemoryRequirements(device, buffer, &requirements);

        const std::uint32_t type = FindMemoryType(
            requirements.memoryTypeBits,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
            VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        if (type == UINT32_MAX) {
            Logger::Error("No host-visible coherent Vulkan memory type is available.");
            return false;
        }

        VkMemoryAllocateInfo allocation{
            VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        allocation.allocationSize = requirements.size;
        allocation.memoryTypeIndex = type;

        if (vkAllocateMemory(device, &allocation, nullptr, &memory) !=
            VK_SUCCESS) {
            return false;
        }

        vkBindBufferMemory(device, buffer, memory, 0);

        void* mapped = nullptr;
        if (vkMapMemory(device, memory, 0, size, 0, &mapped) != VK_SUCCESS) {
            return false;
        }
        std::memcpy(mapped, source, static_cast<std::size_t>(size));
        vkUnmapMemory(device, memory);
        return true;
    }

    bool CreateDepthResources()
    {
        VkImageCreateInfo image{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        image.imageType = VK_IMAGE_TYPE_2D;
        image.extent = {extent.width, extent.height, 1};
        image.mipLevels = 1;
        image.arrayLayers = 1;
        image.format = depth_format;
        image.tiling = VK_IMAGE_TILING_OPTIMAL;
        image.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        image.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
        image.samples = VK_SAMPLE_COUNT_1_BIT;
        image.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

        if (vkCreateImage(device, &image, nullptr, &depth_image) != VK_SUCCESS) {
            return false;
        }

        VkMemoryRequirements requirements{};
        vkGetImageMemoryRequirements(device, depth_image, &requirements);
        const std::uint32_t type = FindMemoryType(
            requirements.memoryTypeBits,
            VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (type == UINT32_MAX) {
            return false;
        }

        VkMemoryAllocateInfo allocation{
            VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        allocation.allocationSize = requirements.size;
        allocation.memoryTypeIndex = type;
        if (vkAllocateMemory(device, &allocation, nullptr, &depth_memory) !=
            VK_SUCCESS) {
            return false;
        }
        vkBindImageMemory(device, depth_image, depth_memory, 0);

        VkImageViewCreateInfo view{
            VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        view.image = depth_image;
        view.viewType = VK_IMAGE_VIEW_TYPE_2D;
        view.format = depth_format;
        view.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
        view.subresourceRange.levelCount = 1;
        view.subresourceRange.layerCount = 1;

        return vkCreateImageView(
            device, &view, nullptr, &depth_view) == VK_SUCCESS;
    }

    bool CreateRenderPass()
    {
        std::array<VkAttachmentDescription, 2> attachments{};
        attachments[0].format = swapchain_format;
        attachments[0].samples = VK_SAMPLE_COUNT_1_BIT;
        attachments[0].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        attachments[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        attachments[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        attachments[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        attachments[0].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        attachments[0].finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;

        attachments[1].format = depth_format;
        attachments[1].samples = VK_SAMPLE_COUNT_1_BIT;
        attachments[1].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        attachments[1].storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        attachments[1].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        attachments[1].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        attachments[1].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        attachments[1].finalLayout =
            VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

        VkAttachmentReference color_ref{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkAttachmentReference depth_ref{
            1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};

        VkSubpassDescription subpass{};
        subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        subpass.colorAttachmentCount = 1;
        subpass.pColorAttachments = &color_ref;
        subpass.pDepthStencilAttachment = &depth_ref;

        VkSubpassDependency dependency{};
        dependency.srcSubpass = VK_SUBPASS_EXTERNAL;
        dependency.dstSubpass = 0;
        dependency.srcStageMask =
            VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
            VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
        dependency.dstStageMask = dependency.srcStageMask;
        dependency.dstAccessMask =
            VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
            VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;

        VkRenderPassCreateInfo create{
            VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
        create.attachmentCount = static_cast<std::uint32_t>(attachments.size());
        create.pAttachments = attachments.data();
        create.subpassCount = 1;
        create.pSubpasses = &subpass;
        create.dependencyCount = 1;
        create.pDependencies = &dependency;

        return vkCreateRenderPass(
            device, &create, nullptr, &render_pass) == VK_SUCCESS;
    }

    VkShaderModule CreateShaderModule(const std::vector<char>& code)
    {
        if (code.empty() || code.size() % 4 != 0) {
            return VK_NULL_HANDLE;
        }

        VkShaderModuleCreateInfo create{
            VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        create.codeSize = code.size();
        create.pCode = reinterpret_cast<const std::uint32_t*>(code.data());

        VkShaderModule module = VK_NULL_HANDLE;
        if (vkCreateShaderModule(device, &create, nullptr, &module) !=
            VK_SUCCESS) {
            return VK_NULL_HANDLE;
        }
        return module;
    }

    bool CreateGraphicsPipeline()
    {
        const auto vertex_code = ReadBinaryFile(QORVEXA_VERTEX_SHADER_PATH);
        const auto fragment_code = ReadBinaryFile(QORVEXA_FRAGMENT_SHADER_PATH);
        VkShaderModule vertex = CreateShaderModule(vertex_code);
        VkShaderModule fragment = CreateShaderModule(fragment_code);

        if (vertex == VK_NULL_HANDLE || fragment == VK_NULL_HANDLE) {
            Logger::Error("Could not load compiled Vulkan cube shaders.");
            if (vertex != VK_NULL_HANDLE) vkDestroyShaderModule(device, vertex, nullptr);
            if (fragment != VK_NULL_HANDLE) vkDestroyShaderModule(device, fragment, nullptr);
            return false;
        }

        VkPipelineShaderStageCreateInfo vertex_stage{
            VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
        vertex_stage.stage = VK_SHADER_STAGE_VERTEX_BIT;
        vertex_stage.module = vertex;
        vertex_stage.pName = "main";

        VkPipelineShaderStageCreateInfo fragment_stage{
            VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
        fragment_stage.stage = VK_SHADER_STAGE_FRAGMENT_BIT;
        fragment_stage.module = fragment;
        fragment_stage.pName = "main";

        const std::array<VkPipelineShaderStageCreateInfo, 2> stages{{
            vertex_stage, fragment_stage
        }};

        VkVertexInputBindingDescription binding{};
        binding.binding = 0;
        binding.stride = sizeof(Vertex);
        binding.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;

        std::array<VkVertexInputAttributeDescription, 2> attributes{};
        attributes[0] = {0, 0, VK_FORMAT_R32G32B32_SFLOAT,
                         static_cast<std::uint32_t>(offsetof(Vertex, position))};
        attributes[1] = {1, 0, VK_FORMAT_R32G32B32_SFLOAT,
                         static_cast<std::uint32_t>(offsetof(Vertex, color))};

        VkPipelineVertexInputStateCreateInfo vertex_input{
            VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        vertex_input.vertexBindingDescriptionCount = 1;
        vertex_input.pVertexBindingDescriptions = &binding;
        vertex_input.vertexAttributeDescriptionCount =
            static_cast<std::uint32_t>(attributes.size());
        vertex_input.pVertexAttributeDescriptions = attributes.data();

        VkPipelineInputAssemblyStateCreateInfo assembly{
            VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

        VkViewport viewport{};
        viewport.width = static_cast<float>(extent.width);
        viewport.height = static_cast<float>(extent.height);
        viewport.minDepth = 0.0f;
        viewport.maxDepth = 1.0f;

        VkRect2D scissor{{0, 0}, extent};
        VkPipelineViewportStateCreateInfo viewport_state{
            VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        viewport_state.viewportCount = 1;
        viewport_state.pViewports = &viewport;
        viewport_state.scissorCount = 1;
        viewport_state.pScissors = &scissor;

        VkPipelineRasterizationStateCreateInfo raster{
            VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        raster.polygonMode = VK_POLYGON_MODE_FILL;
        raster.cullMode = VK_CULL_MODE_NONE;
        raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        raster.lineWidth = 1.0f;

        VkPipelineMultisampleStateCreateInfo multisample{
            VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

        VkPipelineDepthStencilStateCreateInfo depth{
            VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
        depth.depthTestEnable = VK_TRUE;
        depth.depthWriteEnable = VK_TRUE;
        depth.depthCompareOp = VK_COMPARE_OP_LESS;

        VkPipelineColorBlendAttachmentState blend_attachment{};
        blend_attachment.colorWriteMask =
            VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
            VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;

        VkPipelineColorBlendStateCreateInfo blend{
            VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        blend.attachmentCount = 1;
        blend.pAttachments = &blend_attachment;

        VkPushConstantRange push_range{};
        push_range.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
        push_range.offset = 0;
        push_range.size = sizeof(Mat4);

        VkPipelineLayoutCreateInfo layout{
            VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        layout.pushConstantRangeCount = 1;
        layout.pPushConstantRanges = &push_range;

        if (vkCreatePipelineLayout(
                device, &layout, nullptr, &pipeline_layout) != VK_SUCCESS) {
            vkDestroyShaderModule(device, vertex, nullptr);
            vkDestroyShaderModule(device, fragment, nullptr);
            return false;
        }

        VkGraphicsPipelineCreateInfo create{
            VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        create.stageCount = static_cast<std::uint32_t>(stages.size());
        create.pStages = stages.data();
        create.pVertexInputState = &vertex_input;
        create.pInputAssemblyState = &assembly;
        create.pViewportState = &viewport_state;
        create.pRasterizationState = &raster;
        create.pMultisampleState = &multisample;
        create.pDepthStencilState = &depth;
        create.pColorBlendState = &blend;
        create.layout = pipeline_layout;
        create.renderPass = render_pass;
        create.subpass = 0;

        const VkResult result = vkCreateGraphicsPipelines(
            device, VK_NULL_HANDLE, 1, &create, nullptr, &pipeline);

        vkDestroyShaderModule(device, vertex, nullptr);
        vkDestroyShaderModule(device, fragment, nullptr);

        if (result != VK_SUCCESS) {
            Logger::Error("Vulkan graphics pipeline creation failed.");
            return false;
        }
        return true;
    }

    bool CreateFramebuffers()
    {
        framebuffers.resize(image_views.size());
        for (std::size_t i = 0; i < image_views.size(); ++i) {
            const std::array<VkImageView, 2> attachments{{
                image_views[i], depth_view
            }};

            VkFramebufferCreateInfo create{
                VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
            create.renderPass = render_pass;
            create.attachmentCount =
                static_cast<std::uint32_t>(attachments.size());
            create.pAttachments = attachments.data();
            create.width = extent.width;
            create.height = extent.height;
            create.layers = 1;

            if (vkCreateFramebuffer(
                    device, &create, nullptr, &framebuffers[i]) != VK_SUCCESS) {
                return false;
            }
        }
        return true;
    }

    bool CreateCommands()
    {
        const QueueFamilies queues = FindQueueFamilies(physical_device);
        VkCommandPoolCreateInfo pool{
            VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pool.queueFamilyIndex = queues.graphics;
        pool.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;

        if (vkCreateCommandPool(
                device, &pool, nullptr, &command_pool) != VK_SUCCESS) {
            return false;
        }

        command_buffers.resize(framebuffers.size());
        VkCommandBufferAllocateInfo allocation{
            VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        allocation.commandPool = command_pool;
        allocation.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocation.commandBufferCount =
            static_cast<std::uint32_t>(command_buffers.size());

        if (vkAllocateCommandBuffers(
                device, &allocation, command_buffers.data()) != VK_SUCCESS) {
            return false;
        }

        for (std::size_t i = 0; i < command_buffers.size(); ++i) {
            VkCommandBufferBeginInfo begin{
                VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
            if (vkBeginCommandBuffer(command_buffers[i], &begin) != VK_SUCCESS) {
                return false;
            }

            std::array<VkClearValue, 2> clear{};
            clear[0].color = {{0.035f, 0.055f, 0.09f, 1.0f}};
            clear[1].depthStencil = {1.0f, 0};

            VkRenderPassBeginInfo render{
                VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
            render.renderPass = render_pass;
            render.framebuffer = framebuffers[i];
            render.renderArea = {{0, 0}, extent};
            render.clearValueCount = static_cast<std::uint32_t>(clear.size());
            render.pClearValues = clear.data();

            vkCmdBeginRenderPass(
                command_buffers[i], &render, VK_SUBPASS_CONTENTS_INLINE);
            vkCmdBindPipeline(
                command_buffers[i], VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);

            const VkDeviceSize offset = 0;
            vkCmdBindVertexBuffers(
                command_buffers[i], 0, 1, &vertex_buffer, &offset);
            vkCmdBindIndexBuffer(
                command_buffers[i], index_buffer, 0, VK_INDEX_TYPE_UINT16);

            vkCmdEndRenderPass(command_buffers[i]);
            if (vkEndCommandBuffer(command_buffers[i]) != VK_SUCCESS) {
                return false;
            }
        }
        return true;
    }

    bool CreateSynchronization()
    {
        VkSemaphoreCreateInfo semaphore{
            VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        fence.flags = VK_FENCE_CREATE_SIGNALED_BIT;

        return vkCreateSemaphore(
                   device, &semaphore, nullptr, &image_available) == VK_SUCCESS &&
               vkCreateSemaphore(
                   device, &semaphore, nullptr, &render_finished) == VK_SUCCESS &&
               vkCreateFence(device, &fence, nullptr, &in_flight) == VK_SUCCESS;
    }

    bool Initialize(Window& target_window)
    {
        window = &target_window;
        if (!CreateInstance() ||
            !CreateSurface(target_window) ||
            !SelectPhysicalDevice() ||
            !CreateLogicalDevice() ||
            !CreateSwapchain(target_window) ||
            !CreateDepthResources() ||
            !CreateRenderPass() ||
            !CreateGraphicsPipeline() ||
            !CreateFramebuffers()) {
            return false;
        }

        std::vector<Vertex> vertices(CubeVertices.begin(), CubeVertices.end());
        std::vector<std::uint16_t> indices(CubeIndices.begin(), CubeIndices.end());
        grid_first_index = static_cast<std::uint32_t>(indices.size());

        constexpr int grid_extent = 20;
        constexpr float grid_y = -1.12f;
        constexpr float half_width = 0.012f;
        auto add_grid_quad = [&](float x0, float z0, float x1, float z1,
                                 const std::array<float, 3>& color) {
            const auto base = static_cast<std::uint16_t>(vertices.size());
            if (x0 == x1) {
                vertices.push_back({{x0-half_width,grid_y,z0},{color[0],color[1],color[2]}});
                vertices.push_back({{x0+half_width,grid_y,z0},{color[0],color[1],color[2]}});
                vertices.push_back({{x1+half_width,grid_y,z1},{color[0],color[1],color[2]}});
                vertices.push_back({{x1-half_width,grid_y,z1},{color[0],color[1],color[2]}});
            } else {
                vertices.push_back({{x0,grid_y,z0-half_width},{color[0],color[1],color[2]}});
                vertices.push_back({{x0,grid_y,z0+half_width},{color[0],color[1],color[2]}});
                vertices.push_back({{x1,grid_y,z1+half_width},{color[0],color[1],color[2]}});
                vertices.push_back({{x1,grid_y,z1-half_width},{color[0],color[1],color[2]}});
            }
            indices.insert(indices.end(), {
                base, static_cast<std::uint16_t>(base+1),
                static_cast<std::uint16_t>(base+2), base,
                static_cast<std::uint16_t>(base+2),
                static_cast<std::uint16_t>(base+3)});
        };

        for (int line = -grid_extent; line <= grid_extent; ++line) {
            const float p = static_cast<float>(line);
            const std::array<float,3> neutral{0.20f,0.25f,0.33f};
            add_grid_quad(p, -static_cast<float>(grid_extent),
                          p, static_cast<float>(grid_extent),
                          line == 0 ? std::array<float,3>{0.95f,0.25f,0.25f} : neutral);
            add_grid_quad(-static_cast<float>(grid_extent), p,
                          static_cast<float>(grid_extent), p,
                          line == 0 ? std::array<float,3>{0.25f,0.65f,1.0f} : neutral);
        }
        grid_index_count = static_cast<std::uint32_t>(indices.size()) - grid_first_index;

        // Screen-space joystick base and thumb, rendered as a small HUD overlay.
        auto add_hud_circle = [&](float center_x, float center_y, float radius,
                                  const std::array<float, 3>& color,
                                  std::uint32_t& first, std::uint32_t& count) {
            first = static_cast<std::uint32_t>(indices.size());
            const auto base = static_cast<std::uint16_t>(vertices.size());
            vertices.push_back({{center_x, center_y, 0.0f}, {color[0],color[1],color[2]}});
            constexpr int segments = 32;
            for (int segment = 0; segment <= segments; ++segment) {
                const float angle = (2.0f * 3.14159265359f * segment) / segments;
                vertices.push_back({{center_x + std::cos(angle)*radius,
                                     center_y + std::sin(angle)*radius, 0.0f},
                                    {color[0],color[1],color[2]}});
            }
            for (int segment = 0; segment < segments; ++segment) {
                indices.push_back(base);
                indices.push_back(static_cast<std::uint16_t>(base+segment+1));
                indices.push_back(static_cast<std::uint16_t>(base+segment+2));
            }
            count = static_cast<std::uint32_t>(indices.size()) - first;
        };
        add_hud_circle(-0.78f, -0.72f, 0.17f, {0.12f,0.19f,0.28f},
                       joystick_base_first_index, joystick_base_index_count);
        add_hud_circle(0.0f, 0.0f, 0.065f, {0.35f,0.72f,1.0f},
                       joystick_thumb_first_index, joystick_thumb_index_count);

        if (!CreateBuffer(
                vertices.size() * sizeof(Vertex), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                vertices.data(), vertex_buffer, vertex_memory) ||
            !CreateBuffer(
                indices.size() * sizeof(std::uint16_t), VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
                indices.data(), index_buffer, index_memory) ||
            !CreateCommands() ||
            !CreateSynchronization()) {
            Logger::Error("Vulkan renderer resource creation failed.");
            return false;
        }

        initialized = true;
        Logger::Info("Vulkan camera, grid platform, and rainbow cube resources ready.");
        return true;
    }

    bool Draw(float delta_time, Window& window)
    {
        if (!initialized) {
            return false;
        }

        vkWaitForFences(device, 1, &in_flight, VK_TRUE, UINT64_MAX);

        std::uint32_t image_index = 0;
        VkResult result = vkAcquireNextImageKHR(
            device, swapchain, UINT64_MAX, image_available,
            VK_NULL_HANDLE, &image_index);

        if (result == VK_ERROR_OUT_OF_DATE_KHR) {
            Logger::Error("Vulkan swapchain became out of date; restart after resizing the window.");
            return false;
        }
        if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR) {
            Logger::Error("Vulkan failed to acquire a swapchain image.");
            return false;
        }

        const float dt = std::clamp(delta_time, 0.0f, 0.05f);
        rotation += dt * 0.9f;

        camera_yaw += window.ConsumeMouseDeltaX() * camera_config.look_sensitivity;
        const float look_y = window.ConsumeMouseDeltaY() * camera_config.look_sensitivity;
        camera_pitch += (camera_config.invert_y ? look_y : -look_y);
        constexpr float pi = 3.14159265359f;
        const float pitch_limit = std::clamp(camera_config.pitch_limit_degrees, 30.0f, 89.0f) * pi / 180.0f;
        camera_pitch = std::clamp(camera_pitch, -pitch_limit, pitch_limit);
        const float move_speed = camera_config.movement_speed * dt;
        const std::array<float, 3> horizontal_forward{
            std::sin(camera_yaw), 0.0f, -std::cos(camera_yaw)};
        const std::array<float, 3> right{
            std::cos(camera_yaw), 0.0f, std::sin(camera_yaw)};
        float move_x = window.GetTouchMoveX();
        float move_y = -window.GetTouchMoveY();
        if (window.IsKeyDown('w')) move_y -= 1.0f;
        if (window.IsKeyDown('s')) move_y += 1.0f;
        if (window.IsKeyDown('d')) move_x += 1.0f;
        if (window.IsKeyDown('a')) move_x -= 1.0f;
        const float move_length = std::sqrt(move_x * move_x + move_y * move_y);
        if (move_length > 1.0f) {
            move_x /= move_length;
            move_y /= move_length;
        }
        for (int i=0;i<3;++i) {
            camera_position[i] += right[i] * move_x * move_speed;
            camera_position[i] += horizontal_forward[i] * move_y * move_speed;
        }
        if (window.IsKeyDown(' ')) camera_position[1] += move_speed;
        if (window.IsKeyDown('x')) camera_position[1] -= move_speed;
        const Mat4 model = Multiply(RotationY(rotation), RotationX(rotation * 0.63f));
        const std::array<float, 3> direction{
            std::cos(camera_pitch) * std::sin(camera_yaw),
            std::sin(camera_pitch),
            -std::cos(camera_pitch) * std::cos(camera_yaw)};
        const Mat4 view = LookAt(camera_position, direction);
        const Mat4 projection = Perspective(
            static_cast<float>(extent.width) /
            static_cast<float>(std::max(extent.height, 1u)), field_of_view);
        const Mat4 transform = Multiply(projection, Multiply(view, model));

        VkCommandBuffer command = command_buffers[image_index];
        vkResetCommandBuffer(command, 0);

        VkCommandBufferBeginInfo begin{
            VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        if (vkBeginCommandBuffer(command, &begin) != VK_SUCCESS) {
            return false;
        }

        std::array<VkClearValue, 2> clear{};
        clear[0].color = {{0.035f, 0.055f, 0.09f, 1.0f}};
        clear[1].depthStencil = {1.0f, 0};

        VkRenderPassBeginInfo render{
            VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        render.renderPass = render_pass;
        render.framebuffer = framebuffers[image_index];
        render.renderArea = {{0, 0}, extent};
        render.clearValueCount = static_cast<std::uint32_t>(clear.size());
        render.pClearValues = clear.data();

        vkCmdBeginRenderPass(command, &render, VK_SUBPASS_CONTENTS_INLINE);
        vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);

        const VkDeviceSize offset = 0;
        vkCmdBindVertexBuffers(command, 0, 1, &vertex_buffer, &offset);
        vkCmdBindIndexBuffer(command, index_buffer, 0, VK_INDEX_TYPE_UINT16);
        const Mat4 grid_transform = Multiply(projection, view);
        vkCmdPushConstants(
            command, pipeline_layout, VK_SHADER_STAGE_VERTEX_BIT,
            0, sizeof(Mat4), &grid_transform);
        vkCmdDrawIndexed(command, grid_index_count, 1,
                         grid_first_index, 0, 0);
        vkCmdPushConstants(
            command, pipeline_layout, VK_SHADER_STAGE_VERTEX_BIT,
            0, sizeof(Mat4), &transform);
        vkCmdDrawIndexed(command, static_cast<std::uint32_t>(CubeIndices.size()),
                         1, 0, 0, 0);

        // Joystick HUD is in clip space and therefore independent of the 3D camera.
        Mat4 identity{};
        identity.value[0] = identity.value[5] = identity.value[10] = identity.value[15] = 1.0f;
        vkCmdPushConstants(command, pipeline_layout, VK_SHADER_STAGE_VERTEX_BIT,
                           0, sizeof(Mat4), &identity);
        vkCmdDrawIndexed(command, joystick_base_index_count, 1,
                         joystick_base_first_index, 0, 0);
        const Mat4 thumb_transform = Translation(
            -0.78f + window.GetTouchMoveX() * 0.10f,
            -0.72f - window.GetTouchMoveY() * 0.10f, 0.0f);
        vkCmdPushConstants(command, pipeline_layout, VK_SHADER_STAGE_VERTEX_BIT,
                           0, sizeof(Mat4), &thumb_transform);
        vkCmdDrawIndexed(command, joystick_thumb_index_count, 1,
                         joystick_thumb_first_index, 0, 0);
        vkCmdEndRenderPass(command);

        if (vkEndCommandBuffer(command) != VK_SUCCESS) {
            return false;
        }

        vkResetFences(device, 1, &in_flight);

        const VkPipelineStageFlags wait_stage =
            VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.waitSemaphoreCount = 1;
        submit.pWaitSemaphores = &image_available;
        submit.pWaitDstStageMask = &wait_stage;
        submit.commandBufferCount = 1;
        submit.pCommandBuffers = &command;
        submit.signalSemaphoreCount = 1;
        submit.pSignalSemaphores = &render_finished;

        if (vkQueueSubmit(graphics_queue, 1, &submit, in_flight) != VK_SUCCESS) {
            Logger::Error("Vulkan graphics queue submission failed.");
            return false;
        }

        VkPresentInfoKHR present{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
        present.waitSemaphoreCount = 1;
        present.pWaitSemaphores = &render_finished;
        present.swapchainCount = 1;
        present.pSwapchains = &swapchain;
        present.pImageIndices = &image_index;

        result = vkQueuePresentKHR(present_queue, &present);
        if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR) {
            Logger::Error("Vulkan presentation failed; window resize may require a restart.");
            return false;
        }
        return true;
    }

    void Shutdown()
    {
        if (device != VK_NULL_HANDLE) {
            vkDeviceWaitIdle(device);

            if (in_flight != VK_NULL_HANDLE) vkDestroyFence(device, in_flight, nullptr);
            if (render_finished != VK_NULL_HANDLE) vkDestroySemaphore(device, render_finished, nullptr);
            if (image_available != VK_NULL_HANDLE) vkDestroySemaphore(device, image_available, nullptr);

            if (command_pool != VK_NULL_HANDLE) vkDestroyCommandPool(device, command_pool, nullptr);

            for (VkFramebuffer framebuffer : framebuffers) {
                vkDestroyFramebuffer(device, framebuffer, nullptr);
            }

            if (pipeline != VK_NULL_HANDLE) vkDestroyPipeline(device, pipeline, nullptr);
            if (pipeline_layout != VK_NULL_HANDLE) vkDestroyPipelineLayout(device, pipeline_layout, nullptr);
            if (render_pass != VK_NULL_HANDLE) vkDestroyRenderPass(device, render_pass, nullptr);

            if (vertex_buffer != VK_NULL_HANDLE) vkDestroyBuffer(device, vertex_buffer, nullptr);
            if (vertex_memory != VK_NULL_HANDLE) vkFreeMemory(device, vertex_memory, nullptr);
            if (index_buffer != VK_NULL_HANDLE) vkDestroyBuffer(device, index_buffer, nullptr);
            if (index_memory != VK_NULL_HANDLE) vkFreeMemory(device, index_memory, nullptr);

            if (depth_view != VK_NULL_HANDLE) vkDestroyImageView(device, depth_view, nullptr);
            if (depth_image != VK_NULL_HANDLE) vkDestroyImage(device, depth_image, nullptr);
            if (depth_memory != VK_NULL_HANDLE) vkFreeMemory(device, depth_memory, nullptr);

            for (VkImageView view : image_views) {
                vkDestroyImageView(device, view, nullptr);
            }
            if (swapchain != VK_NULL_HANDLE) vkDestroySwapchainKHR(device, swapchain, nullptr);
            vkDestroyDevice(device, nullptr);
        }

        if (surface != VK_NULL_HANDLE && instance != VK_NULL_HANDLE) {
            vkDestroySurfaceKHR(instance, surface, nullptr);
        }
        if (instance != VK_NULL_HANDLE) {
            vkDestroyInstance(instance, nullptr);
        }

        instance = VK_NULL_HANDLE;
        surface = VK_NULL_HANDLE;
        window = nullptr;
        physical_device = VK_NULL_HANDLE;
        device = VK_NULL_HANDLE;
        initialized = false;
    }
};

VulkanRenderer::VulkanRenderer()
    : impl_(std::make_unique<Impl>())
{
}

VulkanRenderer::~VulkanRenderer()
{
    Shutdown();
}

bool VulkanRenderer::Initialize(Window& window)
{
    if (impl_->initialized) {
        return true;
    }
    return impl_->Initialize(window);
}

bool VulkanRenderer::DrawFrame(float delta_time)
{
    return impl_->window != nullptr && impl_->Draw(delta_time, *impl_->window);
}

void VulkanRenderer::SetFieldOfView(float degrees) noexcept
{
    if (impl_) {
        impl_->field_of_view = std::clamp(degrees, 30.0f, 110.0f);
        impl_->camera_config.field_of_view_degrees = impl_->field_of_view;
    }
}

float VulkanRenderer::GetFieldOfView() const noexcept
{
    return impl_ ? impl_->field_of_view : 75.0f;
}

void VulkanRenderer::SetCameraConfig(const CameraConfig& config) noexcept
{
    if (!impl_) return;
    impl_->camera_config = config;
    impl_->camera_config.field_of_view_degrees = std::clamp(config.field_of_view_degrees, 30.0f, 110.0f);
    impl_->camera_config.movement_speed = std::clamp(config.movement_speed, 0.1f, 30.0f);
    impl_->camera_config.look_sensitivity = std::clamp(config.look_sensitivity, 0.0001f, 0.02f);
    impl_->camera_config.pitch_limit_degrees = std::clamp(config.pitch_limit_degrees, 30.0f, 89.0f);
    impl_->field_of_view = impl_->camera_config.field_of_view_degrees;
}

CameraConfig VulkanRenderer::GetCameraConfig() const noexcept
{
    return impl_ ? impl_->camera_config : CameraConfig{};
}

void VulkanRenderer::Shutdown()
{
    if (impl_) {
        impl_->Shutdown();
    }
}

bool VulkanRenderer::IsInitialized() const noexcept
{
    return impl_ && impl_->initialized;
}

}
