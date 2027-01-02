#include "graphics/vulkan/VulkanRenderer.hpp"
#include "graphics/vulkan/TextureStreamer.hpp"
#include "graphics/effects/ExplosionSim.hpp"
#include "vehicles/VehicleModel.hpp"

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
#include <filesystem>
#include <cstdlib>
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <limits>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Qorvexa {
namespace {

struct Vertex {
    float position[3];
    float color[3];
    float normal[3]{0.0f, 1.0f, 0.0f};
    float material[3]{0.82f, 0.0f, 0.0f};
    float wind[4]{0.0f, 0.0f, 0.0f, 0.0f};
};

struct Mat4 {
    float value[16]{};
};

struct PushConstants {
    Mat4 transform{};
    float camera_time[4]{};
};

struct InstanceData {
    float transform[16]{};
    float color[4]{1.0f,1.0f,1.0f,1.0f};
};

bool SphereVisibleInClip(const Mat4& matrix,
                         const std::array<float,3>& center,
                         float radius)
{
    const float x=center[0], y=center[1], z=center[2];
    const float cx=matrix.value[0]*x+matrix.value[4]*y+
                   matrix.value[8]*z+matrix.value[12];
    const float cy=matrix.value[1]*x+matrix.value[5]*y+
                   matrix.value[9]*z+matrix.value[13];
    const float cz=matrix.value[2]*x+matrix.value[6]*y+
                   matrix.value[10]*z+matrix.value[14];
    const float cw=matrix.value[3]*x+matrix.value[7]*y+
                   matrix.value[11]*z+matrix.value[15];
    const float rx=radius*std::sqrt(matrix.value[0]*matrix.value[0]+
                                    matrix.value[4]*matrix.value[4]+
                                    matrix.value[8]*matrix.value[8]);
    const float ry=radius*std::sqrt(matrix.value[1]*matrix.value[1]+
                                    matrix.value[5]*matrix.value[5]+
                                    matrix.value[9]*matrix.value[9]);
    const float rz=radius*std::sqrt(matrix.value[2]*matrix.value[2]+
                                    matrix.value[6]*matrix.value[6]+
                                    matrix.value[10]*matrix.value[10]);
    // w also changes across the sphere, so the side planes need its extent
    // too. Without it, chunks beside or just behind the camera vanish.
    const float rw=radius*std::sqrt(matrix.value[3]*matrix.value[3]+
                                    matrix.value[7]*matrix.value[7]+
                                    matrix.value[11]*matrix.value[11]);
    const float far_w=cw+rw;
    return far_w>0.0f &&
           cx+rx>=-far_w && cx-rx<=far_w &&
           cy+ry>=-far_w && cy-ry<=far_w &&
           cz+rz>=0.0f && cz-rz<=far_w;
}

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

Mat4 Perspective(float aspect, float fov_degrees)
{
    constexpr float near_plane = 0.1f;
    constexpr float far_plane = 20000.0f;
    constexpr float pi = 3.14159265359f;
    const float fov = std::clamp(fov_degrees, 30.0f, 110.0f) * pi / 180.0f;
    const float scale = 1.0f / std::tan(fov * 0.5f);

    Mat4 result{};
    result.value[0] = scale / std::max(aspect, 0.01f);
    result.value[5] = -scale;
    // Reversed depth (near = 1, far = 0): with a float depth buffer this keeps
    // road paint and deck layers apart at long range instead of flickering.
    result.value[10] = near_plane / (far_plane - near_plane);
    result.value[11] = -1.0f;
    result.value[14] = (far_plane * near_plane) / (far_plane - near_plane);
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
    struct TerrainDraw {
        std::array<std::uint32_t,4> first_index{};
        std::array<std::uint32_t,4> index_count{};
        std::array<float,3> center{};
        float radius = 0.0f;
    };

    struct CityChunkDraw {
        std::array<float,3> center{};
        float radius = 0.0f;
        std::uint32_t first_all = 0;
        std::uint32_t count_all = 0;
        std::uint32_t first_far = 0;
        std::uint32_t count_far = 0;
        std::uint32_t proxy_instance = 0;
    };

    struct StaticWorldChunkDraw {
        std::array<float,3> center{};
        float radius = 0.0f;
        std::uint32_t first_index = 0;
        std::uint32_t index_count = 0;
    };

    struct WindNode {
        std::array<float, 3> position{};
        std::array<float, 3> velocity{};
        float height = 0.0f;
        float tree_phase = 0.0f;
        float leaf_phase = 0.0f;
        float foliage = 0.0f;
        float inverse_mass = 1.0f;
        bool anchored = false;
    };

    struct WindSpring {
        std::uint32_t a = 0;
        std::uint32_t b = 0;
        float rest_length = 0.0f;
        float stiffness = 0.85f;
    };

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
    void* vertex_mapped = nullptr;
    std::vector<Vertex> rest_vertices;
    std::vector<TerrainDraw> terrain_draws;
    std::vector<StaticWorldChunkDraw> static_world_chunks;
    std::uint32_t terrain_end_index = 0;
    std::uint32_t sky_first_index = 0;
    std::uint32_t sky_index_count = 0;
    std::vector<WindNode> wind_nodes;
    std::vector<WindSpring> wind_springs;
    std::vector<std::uint32_t> vertex_wind_node;
    std::vector<std::array<float, 3>> wind_previous_positions;
    VkBuffer index_buffer = VK_NULL_HANDLE;
    VkDeviceMemory index_memory = VK_NULL_HANDLE;
    VkBuffer instance_buffer = VK_NULL_HANDLE;
    VkDeviceMemory instance_memory = VK_NULL_HANDLE;
    VkPipeline occlusion_pipeline = VK_NULL_HANDLE;
    VkPipeline effect_pipeline = VK_NULL_HANDLE; // blended, no depth writes
    ExplosionSim explosion;
    // AI cars: physics, their matrices and their index ranges.
    Vehicles::Traffic traffic;
    VkBuffer car_buffer = VK_NULL_HANDLE;
    VkDeviceMemory car_memory = VK_NULL_HANDLE;
    void* car_mapped = nullptr;
    std::uint32_t car_first_index = 0, car_index_count = 0;
    std::uint32_t car_glass_first = 0, car_glass_count = 0;
    std::vector<float> road_heights; // grid under the driving loop
    float road_grid_x = 0, road_grid_z = 0;
    int road_grid_width = 0, road_grid_depth = 0;
    VkBuffer explosion_buffer = VK_NULL_HANDLE;
    VkDeviceMemory explosion_memory = VK_NULL_HANDLE;
    void* explosion_mapped = nullptr;
    VkDescriptorSetLayout explosion_set_layout = VK_NULL_HANDLE;
    VkDescriptorPool explosion_pool = VK_NULL_HANDLE;
    VkDescriptorSet explosion_set = VK_NULL_HANDLE;
    std::uint32_t effect_first_index = 0;
    std::uint32_t effect_index_count = 0;
    VkQueryPool city_occlusion_queries = VK_NULL_HANDLE;
    TextureStreamer texture_streamer{32u*1024u*1024u};
    std::vector<CityChunkDraw> city_chunks;
    std::vector<RoadLaneSegment> road_lane_segments;
    std::vector<VkBool32> city_occlusion_visible;
    std::vector<VkBool32> city_query_pending;
    bool occlusion_has_frame = false;
    bool occlusion_queries_supported = false;
    std::uint32_t building_first_index = 0;
    std::uint32_t building_index_count = 0;
    std::uint64_t world_memory_budget = 0;

    VkSemaphore image_available = VK_NULL_HANDLE;
    VkSemaphore render_finished = VK_NULL_HANDLE;
    VkFence in_flight = VK_NULL_HANDLE;

    float field_of_view = 75.0f;
    // Downtown plaza is the starting point; the central 3x3 lots are empty.
    std::array<float, 3> camera_position{0.0f, 20.22f, 0.0f};
    float camera_yaw = 0.0f;
    float camera_pitch = -0.08f;
    float vertical_velocity = 0.0f;
    bool flight_mode = true;
    bool flight_toggle_was_down = false;
    float elapsed_time = 0.0f;
    std::uint32_t world_first_index = 0;
    std::uint32_t world_index_count = 0;
    std::uint32_t joystick_base_first_index = 0;
    std::uint32_t joystick_base_index_count = 0;
    std::uint32_t joystick_thumb_first_index = 0;
    std::uint32_t joystick_thumb_index_count = 0;
    std::array<std::uint32_t,4> flight_button_first{};
    std::array<std::uint32_t,4> flight_button_count{};
    CameraConfig camera_config{};
    Window* window = nullptr;
    bool initialized = false;
    bool test_ground = false;
    int teleport_pipe_fd = -1;
    static constexpr const char* teleport_pipe_path = ".qorvexa-teleport.fifo";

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
        application.applicationVersion = VK_MAKE_VERSION(0, 6, 0);
        application.pEngineName = "Qorvexa Engine";
        application.engineVersion = VK_MAKE_VERSION(0, 6, 0);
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

        int best_score = std::numeric_limits<int>::min();
        VkPhysicalDevice best_device = VK_NULL_HANDLE;
        VkPhysicalDeviceProperties best_properties{};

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

            VkPhysicalDeviceProperties properties{};
            vkGetPhysicalDeviceProperties(candidate, &properties);

            int score = 0;
            switch (properties.deviceType) {
                case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU: score = 5000; break;
                case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: score = 4000; break;
                case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU: score = 2500; break;
                case VK_PHYSICAL_DEVICE_TYPE_CPU: score = 1000; break;
                default: score = 500; break;
            }
            score += static_cast<int>(std::min(properties.limits.maxImageDimension2D, 16384u) / 64u);
            if (score > best_score) {
                best_score = score;
                best_device = candidate;
                best_properties = properties;
            }
        }

        if (best_device == VK_NULL_HANDLE) {
            Logger::Error("No Vulkan device supports graphics and X11 presentation.");
            return false;
        }

        physical_device = best_device;
        Logger::Info(std::string("Selected Vulkan device: ") + best_properties.deviceName);
        Logger::Info(best_properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU
            ? "Vulkan is using a CPU software renderer; GPU acceleration is unavailable."
            : "Vulkan hardware GPU selected.");
        return true;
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
        // Occlusion queries are core Vulkan functionality. Only precise
        // occlusion queries are an optional device feature; this renderer
        // uses the ordinary non-precise query path and enables no optional bit.
        VkPhysicalDeviceFeatures features{};
        const char* occlusion_setting=std::getenv("QORVEXA_OCCLUSION");
        occlusion_queries_supported=
            occlusion_setting!=nullptr && std::strcmp(occlusion_setting,"1")==0;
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

        // FIFO is guaranteed by Vulkan, avoids an extra queued frame on
        // mobile devices, and lets the display control pacing and power use.
        const VkPresentModeKHR present_mode = VK_PRESENT_MODE_FIFO_KHR;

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

        // Use the surface minimum to avoid allocating an unnecessary extra
        // full-resolution swapchain image on memory-constrained mobile devices.
        std::uint32_t image_count = capabilities.minImageCount;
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

    // Storage buffer holding the simulated particles. One frame is in flight,
    // so it is safe to rewrite after waiting on the fence.
    // A loop around four downtown streets, in the right-hand lane.
    template<class Paths, class Surface>
    void BuildDrivingLoop(const Paths& paths, int road_half, const Surface& surface)
    {
        using Vehicles::V3;
        const auto street=[&](int line,int pair) { // pair 0: west-east, 2: north-south
            std::vector<V3> out;
            const std::size_t first=static_cast<std::size_t>((line+road_half)*4+pair);
            for(std::size_t p=first;p<first+2;++p)
                for(std::size_t i=0;i+1<paths[p].points.size();++i) {
                    const V3 a{paths[p].points[i][0],0,paths[p].points[i][1]};
                    const V3 b{paths[p].points[i+1][0],0,paths[p].points[i+1][1]};
                    const int steps=std::max(1,static_cast<int>(Vehicles::Length(b-a)));
                    for(int k=0;k<steps;++k) out.push_back(a+(b-a)*(static_cast<float>(k)/steps));
                }
            return out;
        };
        const std::array<std::vector<V3>,4> sides{street(-2,0),street(1,2),street(1,0),street(-2,2)};
        const auto meet=[](const std::vector<V3>& a,const std::vector<V3>& b) {
            std::pair<int,int> best{0,0};
            float nearest=1.0e12f;
            for(int i=0;i<static_cast<int>(a.size());++i)
                for(int j=0;j<static_cast<int>(b.size());++j) {
                    const V3 d=a[i]-b[j];
                    if(Vehicles::Dot(d,d)<nearest) { nearest=Vehicles::Dot(d,d); best={i,j}; }
                }
            return best;
        };
        std::vector<V3> loop;
        for(int k=0;k<4;++k) {
            const int from=meet(sides[(k+3)%4],sides[k]).second;
            const int to=meet(sides[k],sides[(k+1)%4]).first;
            const int step=to>from?1:-1;
            for(int i=from;i!=to;i+=step) loop.push_back(sides[k][i]);
        }
        const int n=static_cast<int>(loop.size());
        if(n<100) return;
        std::vector<V3> round(n); // soften the corners, then move into the lane
        for(int i=0;i<n;++i) {
            V3 sum{};
            for(int k=-9;k<=9;++k) sum=sum+loop[((i+k)%n+n)%n];
            round[i]=sum*(1.0f/19.0f);
        }
        float x0=1.0e9f,z0=1.0e9f,x1=-1.0e9f,z1=-1.0e9f;
        traffic.route.points.clear();
        for(int i=0;i<n;++i) {
            const V3 f=Vehicles::Normal(round[(i+1)%n]-round[(i+n-1)%n]);
            V3 q=round[i]+V3{-f.z,0,f.x}*2.8f;
            q.y=surface(q.x,q.z)+0.82f;
            traffic.route.points.push_back(q);
            x0=std::min(x0,q.x);x1=std::max(x1,q.x);z0=std::min(z0,q.z);z1=std::max(z1,q.z);
        }
        road_grid_x=x0-10.0f;road_grid_z=z0-10.0f;
        road_grid_width=static_cast<int>((x1-x0+20.0f)/2.0f)+2;
        road_grid_depth=static_cast<int>((z1-z0+20.0f)/2.0f)+2;
        road_heights.resize(static_cast<std::size_t>(road_grid_width)*road_grid_depth);
        for(int z=0;z<road_grid_depth;++z)
            for(int x=0;x<road_grid_width;++x)
                road_heights[static_cast<std::size_t>(z)*road_grid_width+x]=
                    surface(road_grid_x+x*2.0f,road_grid_z+z*2.0f)+0.82f;
        traffic.ground=[this](float x,float z) {
            const float u=std::clamp((x-road_grid_x)/2.0f,0.0f,road_grid_width-1.001f);
            const float v=std::clamp((z-road_grid_z)/2.0f,0.0f,road_grid_depth-1.001f);
            const int i=static_cast<int>(u),j=static_cast<int>(v);
            const float fx=u-i,fz=v-j;
            const float* row=&road_heights[static_cast<std::size_t>(j)*road_grid_width+i];
            return (row[0]*(1-fx)+row[1]*fx)*(1-fz)+
                   (row[road_grid_width]*(1-fx)+row[road_grid_width+1]*fx)*fz;
        };
        traffic.Reset();
    }

    bool CreateExplosionResources()
    {
        if (explosion_set != VK_NULL_HANDLE) return true;
        const ExplosionSim::Gpu empty{};
        if (!CreateBuffer(sizeof(empty), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, &empty,
                          explosion_buffer, explosion_memory, &explosion_mapped)) return false;
        const std::array<Vehicles::Matrix,Vehicles::Traffic::Count*Vehicles::PartCount> noCars{};
        if (!CreateBuffer(sizeof(noCars), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, noCars.data(),
                          car_buffer, car_memory, &car_mapped)) return false;
        VkDescriptorSetLayoutBinding binding{};
        binding.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        binding.descriptorCount = 1;
        binding.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
        VkDescriptorSetLayoutCreateInfo set_layout{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        std::array<VkDescriptorSetLayoutBinding,2> bindings{binding, binding};
        bindings[1].binding = 1;
        set_layout.bindingCount = 2;
        set_layout.pBindings = bindings.data();
        if (vkCreateDescriptorSetLayout(device, &set_layout, nullptr, &explosion_set_layout) != VK_SUCCESS) return false;
        const VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2};
        VkDescriptorPoolCreateInfo pool{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pool.maxSets = 1;
        pool.poolSizeCount = 1;
        pool.pPoolSizes = &size;
        if (vkCreateDescriptorPool(device, &pool, nullptr, &explosion_pool) != VK_SUCCESS) return false;
        VkDescriptorSetAllocateInfo allocate{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        allocate.descriptorPool = explosion_pool;
        allocate.descriptorSetCount = 1;
        allocate.pSetLayouts = &explosion_set_layout;
        if (vkAllocateDescriptorSets(device, &allocate, &explosion_set) != VK_SUCCESS) return false;
        const VkDescriptorBufferInfo info{explosion_buffer, 0, sizeof(empty)};
        VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.dstSet = explosion_set;
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        write.pBufferInfo = &info;
        vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
        const VkDescriptorBufferInfo cars{car_buffer, 0, VK_WHOLE_SIZE};
        write.dstBinding = 1;
        write.pBufferInfo = &cars;
        vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
        return true;
    }

    bool CreateBuffer(
        VkDeviceSize size,
        VkBufferUsageFlags usage,
        const void* source,
        VkBuffer& buffer,
        VkDeviceMemory& memory,
        void** persistent_mapping = nullptr)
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
        if (persistent_mapping != nullptr) {
            *persistent_mapping = mapped;
        } else {
            vkUnmapMemory(device, memory);
        }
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

        std::array<VkVertexInputBindingDescription, 2> bindings{};
        bindings[0].binding = 0;
        bindings[0].stride = sizeof(Vertex);
        bindings[0].inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
        bindings[1].binding = 1;
        bindings[1].stride = sizeof(InstanceData);
        bindings[1].inputRate = VK_VERTEX_INPUT_RATE_INSTANCE;

        std::array<VkVertexInputAttributeDescription, 10> attributes{};
        attributes[0] = {0, 0, VK_FORMAT_R32G32B32_SFLOAT,
                         static_cast<std::uint32_t>(offsetof(Vertex, position))};
        attributes[1] = {1, 0, VK_FORMAT_R32G32B32_SFLOAT,
                         static_cast<std::uint32_t>(offsetof(Vertex, color))};
        attributes[2] = {2, 0, VK_FORMAT_R32G32B32_SFLOAT,
                         static_cast<std::uint32_t>(offsetof(Vertex, normal))};
        attributes[3] = {3, 0, VK_FORMAT_R32G32B32_SFLOAT,
                         static_cast<std::uint32_t>(offsetof(Vertex, material))};
        attributes[4] = {4, 0, VK_FORMAT_R32G32B32A32_SFLOAT,
                         static_cast<std::uint32_t>(offsetof(Vertex, wind))};
        attributes[5] = {5, 1, VK_FORMAT_R32G32B32A32_SFLOAT,
                         static_cast<std::uint32_t>(offsetof(InstanceData, transform))};
        attributes[6] = {6, 1, VK_FORMAT_R32G32B32A32_SFLOAT,
                         static_cast<std::uint32_t>(offsetof(InstanceData, transform) + 4*sizeof(float))};
        attributes[7] = {7, 1, VK_FORMAT_R32G32B32A32_SFLOAT,
                         static_cast<std::uint32_t>(offsetof(InstanceData, transform) + 8*sizeof(float))};
        attributes[8] = {8, 1, VK_FORMAT_R32G32B32A32_SFLOAT,
                         static_cast<std::uint32_t>(offsetof(InstanceData, transform) + 12*sizeof(float))};
        attributes[9] = {9, 1, VK_FORMAT_R32G32B32A32_SFLOAT,
                         static_cast<std::uint32_t>(offsetof(InstanceData, color))};

        VkPipelineVertexInputStateCreateInfo vertex_input{
            VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        vertex_input.vertexBindingDescriptionCount = static_cast<std::uint32_t>(bindings.size());
        vertex_input.pVertexBindingDescriptions = bindings.data();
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
        depth.depthCompareOp = VK_COMPARE_OP_GREATER;

        VkPipelineColorBlendAttachmentState blend_attachment{};
        blend_attachment.colorWriteMask =
            VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
            VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        // Alpha blending is used by the cinematic test-ground atmosphere.
        // Opaque world materials continue to output alpha=1.
        blend_attachment.blendEnable = VK_TRUE;
        blend_attachment.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
        blend_attachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        blend_attachment.colorBlendOp = VK_BLEND_OP_ADD;
        blend_attachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        blend_attachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        blend_attachment.alphaBlendOp = VK_BLEND_OP_ADD;

        VkPipelineColorBlendStateCreateInfo blend{
            VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        blend.attachmentCount = 1;
        blend.pAttachments = &blend_attachment;

        VkPushConstantRange push_range{};
        push_range.stageFlags =
            VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
        push_range.offset = 0;
        push_range.size = sizeof(PushConstants);

        VkPipelineLayoutCreateInfo layout{
            VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        layout.pushConstantRangeCount = 1;
        layout.pPushConstantRanges = &push_range;
        if (!CreateExplosionResources()) {
            vkDestroyShaderModule(device, vertex, nullptr);
            vkDestroyShaderModule(device, fragment, nullptr);
            return false;
        }
        layout.setLayoutCount = 1;
        layout.pSetLayouts = &explosion_set_layout;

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
        if (result == VK_SUCCESS) {
            depth.depthWriteEnable = VK_FALSE;
            const VkResult effect_result = vkCreateGraphicsPipelines(
                device, VK_NULL_HANDLE, 1, &create, nullptr, &effect_pipeline);
            depth.depthWriteEnable = VK_TRUE;
            if (effect_result != VK_SUCCESS) {
                Logger::Error("Effect pipeline creation failed.");
                effect_pipeline = VK_NULL_HANDLE;
            }
        }
        if (result == VK_SUCCESS && occlusion_queries_supported) {
            // Mobile devices default to frustum/LOD culling. Enable the
            // additional proxy draws and queries only for explicit A/B tests.
            blend_attachment.colorWriteMask = 0;
            depth.depthWriteEnable = VK_FALSE;
            const VkResult query_result = vkCreateGraphicsPipelines(
                device, VK_NULL_HANDLE, 1, &create, nullptr, &occlusion_pipeline);
            if (query_result != VK_SUCCESS) {
                vkDestroyPipeline(device, pipeline, nullptr);
                pipeline = VK_NULL_HANDLE;
            }
        }

        vkDestroyShaderModule(device, vertex, nullptr);
        vkDestroyShaderModule(device, fragment, nullptr);

        if (result != VK_SUCCESS ||
            (occlusion_queries_supported && occlusion_pipeline == VK_NULL_HANDLE)) {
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
            clear[0].color = {{0.32f, 0.56f, 0.88f, 1.0f}};
            clear[1].depthStencil = {0.0f, 0};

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
                command_buffers[i], index_buffer, 0, VK_INDEX_TYPE_UINT32);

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
        if(texture_streamer.Start()) {
            const std::filesystem::path texture_directory{"assets/textures"};
            std::error_code texture_fs_error;
            if(std::filesystem::exists(texture_directory,texture_fs_error) && !texture_fs_error) {
                for(const auto& entry:std::filesystem::directory_iterator(texture_directory,texture_fs_error)) {
                    if(texture_fs_error) break;
                    if(entry.is_regular_file(texture_fs_error) && !texture_fs_error &&
                       entry.path().extension()==".ppm")
                        texture_streamer.Request(entry.path().string());
                }
            }
            Logger::Info("Async PPM texture decode queue ready (32 MiB CPU staging budget).");
        } else {
            Logger::Warning("Texture streaming worker could not start; synchronous asset loading remains available.");
        }
#ifdef __linux__
        if (mkfifo(teleport_pipe_path, 0600) != 0 && errno != EEXIST) {
            Logger::Warning("Could not create teleport FIFO; shell teleport commands are unavailable.");
        } else {
            struct stat pipe_status{};
            if (stat(teleport_pipe_path, &pipe_status) == 0 && S_ISFIFO(pipe_status.st_mode)) {
                teleport_pipe_fd = open(teleport_pipe_path, O_RDWR | O_NONBLOCK);
                if (teleport_pipe_fd >= 0) {
                    Logger::Info("Shell teleport ready: ./tools/teleport.sh 4.4km");
                }
            } else {
                Logger::Warning("Teleport path exists but is not a FIFO; shell teleport disabled.");
            }
        }
#endif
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

        std::vector<Vertex> vertices;
        std::vector<std::uint32_t> indices;
        std::vector<std::uint32_t> effect_indices;
        road_lane_segments.clear();
        world_first_index = 0;

        auto add_triangle = [&](const std::array<float,3>& a,
                                const std::array<float,3>& b,
                                const std::array<float,3>& d,
                                const std::array<float,3>& color_a,
                                const std::array<float,3>& color_b,
                                const std::array<float,3>& color_d) {
            const auto base = static_cast<std::uint32_t>(vertices.size());
            vertices.push_back({{a[0],a[1],a[2]},{color_a[0],color_a[1],color_a[2]}});
            vertices.push_back({{b[0],b[1],b[2]},{color_b[0],color_b[1],color_b[2]}});
            vertices.push_back({{d[0],d[1],d[2]},{color_d[0],color_d[1],color_d[2]}});
            indices.insert(indices.end(), {base,static_cast<std::uint32_t>(base+1),
                                           static_cast<std::uint32_t>(base+2)});
        };
        auto add_quad = [&](const std::array<float,3>& a,
                            const std::array<float,3>& b,
                            const std::array<float,3>& d,
                            const std::array<float,3>& e,
                            const std::array<float,3>& color) {
            add_triangle(a,b,d,color,color,color);
            add_triangle(a,d,e,color,color,color);
        };
        // Emissive quads are used for lamp lenses. A non-zero phase group
        // marks a traffic signal aspect for the shader's timed red/amber/green cycle.
        auto add_emissive_quad = [&](const std::array<float,3>& a,
                                     const std::array<float,3>& b,
                                     const std::array<float,3>& d,
                                     const std::array<float,3>& e,
                                     const std::array<float,3>& color,
                                     float phase_group) {
            const auto make_vertex=[&](const std::array<float,3>& position) {
                Vertex vertex{};
                for(int axis=0;axis<3;++axis) {
                    vertex.position[axis]=position[static_cast<std::size_t>(axis)];
                    vertex.color[axis]=color[static_cast<std::size_t>(axis)];
                }
                vertex.material[1]=phase_group;
                vertex.material[2]=1.0f;
                return vertex;
            };
            const auto base=static_cast<std::uint32_t>(vertices.size());
            vertices.push_back(make_vertex(a));
            vertices.push_back(make_vertex(b));
            vertices.push_back(make_vertex(d));
            vertices.push_back(make_vertex(e));
            indices.insert(indices.end(),{base,base+1u,base+2u,
                                           base,base+2u,base+3u});
        };

        std::vector<InstanceData> building_instances;
        InstanceData identity_instance{};
        identity_instance.transform[0]=identity_instance.transform[5]=
            identity_instance.transform[10]=identity_instance.transform[15]=1.0f;
        identity_instance.color[0]=identity_instance.color[1]=
            identity_instance.color[2]=identity_instance.color[3]=1.0f;
        building_instances.push_back(identity_instance);

        if (!test_ground) {
        // A 124 km Finnish-style island. The polar grid concentrates samples
        // near the playable centre and progressively reduces detail towards
        // the horizon. World units are metres.
        constexpr float island_radius = 115000.0f;
        constexpr int island_rings = 512;
        constexpr int island_segments = 1024;
        constexpr float pi = 3.14159265359f;
        const auto river_z = [](float x) {
            return 11800.0f * std::sin(x / 14500.0f) +
                   3100.0f * std::sin(x / 3900.0f + 0.7f);
        };
        const auto terrain_height = [&](float x, float z) {
            const float broad = 24.0f * std::sin(x * 0.000115f + 0.4f) *
                                std::cos(z * 0.000092f - 0.8f);
            const float hills = 11.0f * std::sin(x * 0.00039f + z * 0.00021f) *
                                std::sin(z * 0.00031f - x * 0.00017f);
            const float detail = 2.4f * std::sin(x * 0.0041f + z * 0.0027f) *
                                 std::cos(z * 0.0036f);
            const float river_distance = std::abs(z - river_z(x));
            const float river_basin = 17.0f *
                (1.0f - std::clamp(river_distance / 520.0f, 0.0f, 1.0f));
            const auto lake_basin = [&](float cx, float cz, float rx, float rz) {
                const float q = std::sqrt(
                    ((x-cx)*(x-cx))/(rx*rx) + ((z-cz)*(z-cz))/(rz*rz));
                return 22.0f * (1.0f - std::clamp(q, 0.0f, 1.0f));
            };
            const float basin = std::max({river_basin,
                lake_basin(-14500.0f, 9000.0f, 3600.0f, 2600.0f),
                lake_basin(20500.0f, -13500.0f, 2800.0f, 3900.0f),
                lake_basin(40500.0f, 17500.0f, 1900.0f, 1500.0f)});
            return 12.0f + broad + hills + detail - basin;
        };
        // Open sea extends beyond the island coastline; the far clip plane
        // is sized for landscape-scale vistas rather than the old tiny diorama.
        const std::array<float,3> ocean_color{0.035f,0.23f,0.31f};
        add_quad({-260000.0f,-3.0f,-260000.0f},
                 {260000.0f,-3.0f,-260000.0f},
                 {260000.0f,-3.0f,260000.0f},
                 {-260000.0f,-3.0f,260000.0f},ocean_color);

        const std::uint32_t island_base =
            static_cast<std::uint32_t>(vertices.size());
        for (int ring=0; ring<=island_rings; ++ring) {
            const float t=static_cast<float>(ring)/island_rings;
            const float radial=std::pow(t,1.72f);
            for (int segment=0; segment<island_segments; ++segment) {
                const float angle=2.0f*pi*segment/island_segments;
                // Multiple coastline wavelengths form headlands, coves and
                // broad bays rather than a nearly perfect circular island.
                const float shore=1.0f +
                    0.035f*std::sin(angle*3.0f+0.4f) +
                    0.020f*std::sin(angle*7.0f+1.1f) +
                    0.010f*std::sin(angle*13.0f-0.7f) +
                    0.004f*std::sin(angle*29.0f+2.0f);
                const float radius=island_radius*radial*shore;
                const float x=std::cos(angle)*radius;
                const float z=std::sin(angle)*radius;
                const float y=terrain_height(x,z);
                const float edge=std::clamp((1.0f-radial)/0.045f,0.0f,1.0f);
                const float grass=0.5f+0.5f*std::sin(x*0.0007f+z*0.0004f);
                std::array<float,3> color{
                    0.13f+0.055f*grass+0.20f*(1.0f-edge),
                    0.29f+0.13f*grass+0.12f*(1.0f-edge),
                    0.12f+0.045f*grass+0.035f*(1.0f-edge)};
                // A broad pale sand band follows the irregular shoreline.
                float beach=std::clamp((radial-0.895f)/0.095f,0.0f,1.0f);
                beach=beach*beach*(3.0f-2.0f*beach);
                const std::array<float,3> sand{0.66f,0.55f,0.37f};
                for(int channel=0;channel<3;++channel)
                    color[static_cast<std::size_t>(channel)]=
                        color[static_cast<std::size_t>(channel)]*(1.0f-beach)+
                        sand[static_cast<std::size_t>(channel)]*beach;
                vertices.push_back({{x,y,z},{color[0],color[1],color[2]}});
            }
        }
        // Store the terrain as independently cullable radial sectors.
        // The polar spacing expands with distance, providing progressively
        // coarser terrain tessellation towards the island horizon.
        constexpr int ring_chunk=32;
        constexpr int segment_chunk=64;
        for(int ring_block=0;ring_block<island_rings/ring_chunk;++ring_block) {
            for(int segment_block=0;
                segment_block<island_segments/segment_chunk;++segment_block) {
                const int ring_begin=ring_block*ring_chunk;
                const int ring_end=ring_begin+ring_chunk;
                const int segment_begin=segment_block*segment_chunk;
                const int segment_end=segment_begin+segment_chunk;
                TerrainDraw draw{};
                for(int lod=0;lod<4;++lod) {
                    const int stride=1<<lod;
                    draw.first_index[lod]=static_cast<std::uint32_t>(indices.size());
                    for(int ring=ring_begin;ring<ring_end;ring+=stride) {
                        for(int segment=segment_begin;segment<segment_end;segment+=stride) {
                            const std::uint32_t a=island_base+ring*island_segments+segment;
                            const std::uint32_t b=island_base+ring*island_segments+
                                segment+stride;
                            const std::uint32_t d=island_base+(ring+stride)*island_segments+
                                segment+stride;
                            const std::uint32_t e=island_base+(ring+stride)*island_segments+segment;
                            indices.insert(indices.end(),{a,b,d,a,d,e});
                        }
                    }
                    draw.index_count[lod]=
                        static_cast<std::uint32_t>(indices.size())-draw.first_index[lod];
                }
                const float r0=island_radius*std::pow(
                    static_cast<float>(ring_begin)/island_rings,1.72f);
                const float r1=island_radius*std::pow(
                    static_cast<float>(ring_end+1)/island_rings,1.72f);
                const float middle_radius=(r0+r1)*0.5f;
                const float middle_angle=2.0f*pi*
                    (static_cast<float>(segment_begin)+segment_chunk*0.5f)/
                    island_segments;
                const float radial_half=(r1-r0)*0.5f;
                const float arc_half=r1*std::sin(
                    pi*segment_chunk/static_cast<float>(island_segments));
                draw.center={std::cos(middle_angle)*middle_radius,12.0f,
                             std::sin(middle_angle)*middle_radius};
                draw.radius=radial_half+arc_half+100.0f;
                terrain_draws.push_back(draw);
            }
        }
        terrain_end_index=static_cast<std::uint32_t>(indices.size());

        // A broad, winding Finnish river follows a continuous analytic
        // centreline, so its course remains seamless across the landscape.
        constexpr int river_segments=768;
        constexpr float river_half_width=95.0f;
        for(int i=0;i<river_segments;++i) {
            const float x0=-island_radius+200.0f+
                (2.0f*island_radius-400.0f)*i/river_segments;
            const float x1=-island_radius+200.0f+
                (2.0f*island_radius-400.0f)*(i+1)/river_segments;
            const float z0=river_z(x0), z1=river_z(x1);
            const float dx=x1-x0, dz=z1-z0;
            const float inv=1.0f/std::sqrt(dx*dx+dz*dz);
            const float nx=-dz*inv, nz=dx*inv;
            const float y0=terrain_height(x0,z0)+3.0f;
            const float y1=terrain_height(x1,z1)+3.0f;
            add_quad({x0+nx*river_half_width,y0,z0+nz*river_half_width},
                     {x1+nx*river_half_width,y1,z1+nz*river_half_width},
                     {x1-nx*river_half_width,y1,z1-nz*river_half_width},
                     {x0-nx*river_half_width,y0,z0-nz*river_half_width},
                     {0.055f,0.31f,0.37f});
        }

        // Three connected-to-terrain lake basins with calm, dark freshwater.
        const auto add_lake = [&](float cx,float cz,float rx,float rz,float water_y) {
            constexpr int lake_steps=96;
            const std::uint32_t center=static_cast<std::uint32_t>(vertices.size());
            vertices.push_back({{cx,water_y,cz},{0.035f,0.24f,0.29f}});
            const std::uint32_t rim=static_cast<std::uint32_t>(vertices.size());
            for(int i=0;i<=lake_steps;++i) {
                const float a=2.0f*pi*i/lake_steps;
                const float irregular=1.0f+0.025f*std::sin(a*7.0f)+
                                      0.012f*std::sin(a*13.0f+0.5f);
                vertices.push_back({{cx+std::cos(a)*rx*irregular,water_y,
                                     cz+std::sin(a)*rz*irregular},
                                    {0.055f,0.30f,0.36f}});
            }
            for(int i=0;i<lake_steps;++i) {
                indices.insert(indices.end(),{center,rim+static_cast<std::uint32_t>(i),
                                               rim+static_cast<std::uint32_t>(i+1)});
            }
        };
        add_lake(-14500.0f,9000.0f,3600.0f,2600.0f,4.0f);
        add_lake(20500.0f,-13500.0f,2800.0f,3900.0f,4.0f);
        add_lake(40500.0f,17500.0f,1900.0f,1500.0f,4.0f);

        // River crossings connect both banks at three points. The decks
        // have a shallow arch and low parapets, sized for ordinary roads.
        for(float bridge_x : {-26000.0f,0.0f,26000.0f}) {
            const float river_center=river_z(bridge_x);
            const float deck_y=terrain_height(bridge_x,river_center)+9.0f;
            constexpr float half_length=145.0f;
            constexpr float half_width=9.0f;
            constexpr int bridge_sections=12;
            for(int section=0;section<bridge_sections;++section) {
                const float t0=static_cast<float>(section)/bridge_sections;
                const float t1=static_cast<float>(section+1)/bridge_sections;
                const float z0=river_center-half_length+2.0f*half_length*t0;
                const float z1=river_center-half_length+2.0f*half_length*t1;
                const float y0=deck_y+3.0f*(1.0f-std::pow(2.0f*t0-1.0f,2.0f));
                const float y1=deck_y+3.0f*(1.0f-std::pow(2.0f*t1-1.0f,2.0f));
                add_quad({bridge_x-half_width,y0,z0},{bridge_x+half_width,y0,z0},
                         {bridge_x+half_width,y1,z1},{bridge_x-half_width,y1,z1},
                         {0.30f,0.31f,0.32f});
                add_quad({bridge_x-half_width,y0+0.65f,z0},
                         {bridge_x-half_width+0.45f,y0+0.65f,z0},
                         {bridge_x-half_width+0.45f,y1+0.65f,z1},
                         {bridge_x-half_width,y1+0.65f,z1},{0.62f,0.63f,0.61f});
                add_quad({bridge_x+half_width-0.45f,y0+0.65f,z0},
                         {bridge_x+half_width,y0+0.65f,z0},
                         {bridge_x+half_width,y1+0.65f,z1},
                         {bridge_x+half_width-0.45f,y1+0.65f,z1},{0.62f,0.63f,0.61f});
            }
        }

        // Leonida-inspired urban regions are split into 4x4-lot spatial chunks.
        // Buildings share one unit-cube mesh and are transformed/tinted per instance.
        struct CityStyle {
            float x;
            float z;
            int blocks;
            float spacing;
            int kind;
            int group;
            int section;
            const char* name;
        };
        // Four independent urban areas. The original city is expanded around
        // the downtown spawn; the other three are placed across the island.
        // Each entry is one named, connected district of its parent city.
        const CityStyle cities[] = {
            // CITY 1: SOLSTICE CITY — five larger central districts.
            {0.0f,0.0f,17,68.0f,0,0,0,"Solstice Downtown"},
            {-900.0f,0.0f,13,62.0f,1,0,1,"Palmhaven"},
            {900.0f,0.0f,13,62.0f,2,0,2,"Calle Verde"},
            {-450.0f,900.0f,13,62.0f,3,0,3,"Azure Coast"},
            {450.0f,900.0f,13,62.0f,4,0,4,"Ironwood"},

            // CITY 2: PORT AURORA — three compact harbour districts.
            {-48500.0f,36500.0f,9,70.0f,1,1,0,"Harbor Point"},
            {-47950.0f,36500.0f,9,70.0f,2,1,1,"Bellavista"},
            {-47400.0f,36500.0f,9,70.0f,3,1,2,"Old Marina"},

            // CITY 3: CORAL BAY — low-rise coastal and resort neighbourhoods.
            {108000.0f,35000.0f,9,70.0f,3,2,0,"Pelican Point"},
            {107450.0f,35000.0f,9,70.0f,4,2,1,"Seabreeze"},
            {108550.0f,35000.0f,9,70.0f,2,2,2,"Mariner's Row"},

            // CITY 4: GRAND LEONIDA — the island's largest eight-section city.
            {-30000.0f,-85000.0f,13,74.0f,0,3,0,"Crown District"},
            {-30000.0f,-85900.0f,13,74.0f,1,3,1,"Northgate"},
            {-30900.0f,-85000.0f,13,74.0f,2,3,2,"Westhaven"},
            {-29100.0f,-85000.0f,13,74.0f,3,3,3,"Eastbank"},
            {-30900.0f,-84100.0f,13,74.0f,4,3,4,"Magnolia Park"},
            {-30000.0f,-84100.0f,13,74.0f,1,3,5,"Southpoint"},
            {-29100.0f,-84100.0f,13,74.0f,2,3,6,"Bayside"},
            {-29100.0f,-85900.0f,13,74.0f,3,3,7,"Cypress Grove"}
        };
        auto make_instance = [](float cx,float cy,float cz,float sx,float sy,float sz,
                                 const std::array<float,3>& colour,float yaw=0.0f) {
            InstanceData instance{};
            const float cs=std::cos(yaw), sn=std::sin(yaw);
            instance.transform[0]=cs*sx;
            instance.transform[2]=-sn*sx;
            instance.transform[5]=sy;
            instance.transform[8]=sn*sz;
            instance.transform[10]=cs*sz;
            instance.transform[12]=cx;
            instance.transform[13]=cy;
            instance.transform[14]=cz;
            instance.transform[15]=1.0f;
            instance.color[0]=colour[0];
            instance.color[1]=colour[1];
            instance.color[2]=colour[2];
            instance.color[3]=1.0f;
            return instance;
        };

        // ---- Road heights and elevated decks ------------------------------
        // Height of the drawn ground: the terrain mesh is flat between samples,
        // so roads must clear the mesh as well as the analytic height.
        const auto surface=[&](float x,float z) {
            float angle=std::atan2(z,x);
            if(angle<0.0f) angle+=2.0f*pi;
            const float su=angle/(2.0f*pi)*island_segments;
            const int segment=static_cast<int>(su)%island_segments;
            const float radius=std::sqrt(x*x+z*z);
            const float shore=1.0f+0.035f*std::sin(angle*3.0f+0.4f)+0.020f*std::sin(angle*7.0f+1.1f)+
                0.010f*std::sin(angle*13.0f-0.7f)+0.004f*std::sin(angle*29.0f+2.0f);
            const float t=std::pow(std::min(radius/(island_radius*shore),1.0f),1.0f/1.72f);
            const int ring=std::min(static_cast<int>(t*island_rings),island_rings-1);
            float highest=terrain_height(x,z);
            for(int dr=0;dr<2;++dr) for(int ds=0;ds<2;++ds) {
                const auto& v=vertices[island_base+(ring+dr)*island_segments+(segment+ds)%island_segments].position;
                // Only nearby corners matter; far cells are hundreds of metres.
                const float dx=v[0]-x,dz=v[2]-z;
                if(dx*dx+dz*dz<60.0f*60.0f) highest=std::max(highest,v[1]);
                else highest=std::max(highest,std::min(v[1],terrain_height(x,z)+1.0f));
            }
            return highest;
        };
        // Distance outside the nearest city, used to lift motorways into bridges.
        const auto city_distance=[&](float x,float z) {
            float best=1.0e9f;
            for(const CityStyle& c:cities) {
                const float h=static_cast<float>(c.blocks/2)*c.spacing+c.spacing*0.5f;
                const float dx=std::max(std::abs(x-c.x)-h,0.0f),dz=std::max(std::abs(z-c.z)-h,0.0f);
                best=std::min(best,std::sqrt(dx*dx+dz*dz));
            }
            return best;
        };
        struct DeckPoint { float x,y,z,lift; };
        struct Deck { std::vector<DeckPoint> points; int lanes; float laneWidth; bool motorway; };
        std::vector<Deck> decks;
        struct MotorwayRoute { std::array<float,2> p0,p1,p2,p3; bool bridge; };
        const MotorwayRoute motorway_routes[] = {
            {{0.0f,-520.0f},{9000.0f,-19000.0f},{-43000.0f,-52000.0f},{-30000.0f,-84600.0f},true},
            {{-30000.0f,-84600.0f},{-47000.0f,-59000.0f},{-52000.0f,-9000.0f},{-47950.0f,36200.0f},true},
            {{-30000.0f,-84600.0f},{18000.0f,-105000.0f},{90000.0f,-30000.0f},{108000.0f,34800.0f},true},
            {{-47950.0f,36200.0f},{10000.0f,51000.0f},{65000.0f,21000.0f},{108000.0f,34800.0f},false}
        };
        constexpr float city_deck_height=18.0f;
        for(const MotorwayRoute& route:motorway_routes) {
            const auto bezier=[&](float t) {
                const float u=1.0f-t;
                return std::array<float,2>{
                    u*u*u*route.p0[0]+3*u*u*t*route.p1[0]+3*u*t*t*route.p2[0]+t*t*t*route.p3[0],
                    u*u*u*route.p0[1]+3*u*u*t*route.p1[1]+3*u*t*t*route.p2[1]+t*t*t*route.p3[1]};
            };
            Deck deck{{},4,3.75f,true};
            const auto add_point=[&](float t) {
                const auto q=bezier(t);
                const float d=city_distance(q[0],q[1]);
                float k=std::clamp((420.0f-d)/360.0f,0.0f,1.0f);
                k=k*k*(3.0f-2.0f*k);
                float lift=1.5f+k*city_deck_height;
                if(route.bridge) {
                    const float r=std::clamp(std::min((t-0.39f)/0.07f,(0.61f-t)/0.07f),0.0f,1.0f);
                    lift+=r*r*(3.0f-2.0f*r)*10.0f;
                }
                deck.points.push_back({q[0],surface(q[0],q[1])+lift,q[1],lift});
            };
            constexpr int fine=24000;
            auto last=bezier(0.0f);
            float travelled=0.0f;
            add_point(0.0f);
            for(int i=1;i<=fine;++i) {
                const float t=static_cast<float>(i)/fine;
                const auto q=bezier(t);
                travelled+=std::hypot(q[0]-last[0],q[1]-last[1]);
                last=q;
                const float step=city_distance(q[0],q[1])<500.0f?48.0f:320.0f;
                if(travelled>=step || i==fine) { add_point(t); travelled=0.0f; }
            }
            decks.push_back(std::move(deck));
        }
        // Downtown elevated expressway: ramps up, crosses low buildings, ramps down.
        {
            Deck viaduct{{},2,3.5f,false};
            for(int i=0;i<=128;++i) {
                const float x=-640.0f+i*10.0f;
                const float z=-102.0f+14.0f*std::sin(x/190.0f);
                float k=std::clamp((640.0f-std::abs(x))/240.0f,0.0f,1.0f);
                k=k*k*(3.0f-2.0f*k);
                const float lift=1.0f+k*19.0f;
                viaduct.points.push_back({x,surface(x,z)+lift,z,lift});
            }
            decks.push_back(std::move(viaduct));
        }
        const auto deck_half=[](const Deck& d) { return 0.6f+d.lanes*d.laneWidth+(d.motorway?3.0f:1.2f); };
        struct Corridor { float x0,z0,x1,z1,half,lift; };
        std::vector<Corridor> corridors;
        struct Pillar { float x,z,top,half; };
        std::vector<Pillar> pillars;
        for(const Deck& d:decks) {
            float since=0.0f;
            for(std::size_t i=0;i+1<d.points.size();++i) {
                const DeckPoint &a=d.points[i],&b=d.points[i+1];
                if(city_distance(a.x,a.z)<100.0f)
                    corridors.push_back({a.x,a.z,b.x,b.z,deck_half(d),std::min(a.lift,b.lift)});
                since+=std::hypot(b.x-a.x,b.z-a.z);
                const float spacing=city_distance(a.x,a.z)<700.0f?36.0f:200.0f;
                if(since>=spacing && a.lift>5.0f) {
                    since=0.0f;
                    pillars.push_back({a.x,a.z,a.y-1.4f,deck_half(d)});
                }
            }
        }
        // Lowest deck above a footprint, or a huge number when clear.
        const auto deck_clearance=[&](float x,float z,float radius) {
            float lowest=1.0e9f;
            for(const Corridor& c:corridors) {
                const float reach=c.half+radius+1.0f;
                if(x<std::min(c.x0,c.x1)-reach || x>std::max(c.x0,c.x1)+reach ||
                   z<std::min(c.z0,c.z1)-reach || z>std::max(c.z0,c.z1)+reach) continue;
                const float dx=c.x1-c.x0,dz=c.z1-c.z0;
                const float t=std::clamp(((x-c.x0)*dx+(z-c.z0)*dz)/std::max(dx*dx+dz*dz,0.001f),0.0f,1.0f);
                if(std::hypot(x-c.x0-t*dx,z-c.z0-t*dz)<reach) lowest=std::min(lowest,c.lift);
            }
            for(const Pillar& q:pillars)
                if(std::hypot(x-q.x,z-q.z)<radius+2.5f) return 0.0f;
            return lowest;
        };
        std::vector<std::array<float,5>> all_streets;

        // Centre-line segments of the spawn district: x0, z0, x1, z1, width.
        std::vector<std::array<float,5>> spawn_roads;
        for(const CityStyle& city:cities) {
            const int half=city.blocks/2;
            const float cityHalf=static_cast<float>(half)*city.spacing+city.spacing*0.5f;
            const std::array<float,3> asphalt{0.100f,0.097f,0.092f};
            // Roads are built from continuous sampled centre-lines. Each
            // segment overlaps its neighbours, and rounded end caps prevent
            // the visible gaps that appeared at sharp joins and endpoints.
            struct RoadPath {
                std::vector<std::array<float,2>> points;
                float width = 12.0f;
                std::uint32_t id = 0;
            };
            std::vector<RoadPath> road_paths;
            std::uint32_t next_road_id=
                static_cast<std::uint32_t>(city.group*100000+city.section*1000);
            const auto add_curved_road = [&](const std::array<float,2>& p0,
                                             const std::array<float,2>& p1,
                                             const std::array<float,2>& p2,
                                             const std::array<float,2>& p3,
                                             float road_width) {
                constexpr int samples=80;
                RoadPath path{};
                path.width=road_width;
                path.id=next_road_id++;
                path.points.reserve(samples+1);
                for(int sample=0;sample<=samples;++sample) {
                    const float t=static_cast<float>(sample)/samples;
                    const float u=1.0f-t;
                    path.points.push_back({
                        u*u*u*p0[0]+3*u*u*t*p1[0]+3*u*t*t*p2[0]+t*t*t*p3[0],
                        u*u*u*p0[1]+3*u*u*t*p1[1]+3*u*t*t*p2[1]+t*t*t*p3[1]});
                }
                // Roads are collected first. Their geometry is emitted only
                // after every crossing has been found and clipped.
                road_paths.push_back(std::move(path));
            };
            const float span=cityHalf*0.96f;
            // Organic street network: each long street is built from two
            // opposing cubic bends, producing broad S-curves rather than a
            // slightly warped straight grid. Every district gets a distinct
            // deterministic pattern while roads remain connected end-to-end.
            const float district_seed=static_cast<float>(
                city.group*37+city.section*19+city.kind*11);
            const int road_half=city.blocks/2;
            for(int line=-road_half;line<=road_half;++line) {
                const float f=static_cast<float>(line);
                const float offset=f*city.spacing;
                const float phase=district_seed+f*1.713f;
                const float row=offset+
                    std::sin(phase*0.71f)*city.spacing*0.13f;
                const float column=offset-
                    std::cos(phase*0.63f)*city.spacing*0.12f;
                const float bow_a=std::sin(phase*0.91f+1.4f)*
                    city.spacing*0.48f;
                const float bow_b=std::cos(phase*0.83f-0.6f)*
                    city.spacing*0.43f;
                const float end_a=std::sin(phase*0.43f+0.8f)*
                    city.spacing*0.28f;
                const float end_b=std::cos(phase*0.57f-0.3f)*
                    city.spacing*0.30f;
                const float width=(line==0)?(city.group==3?16.0f:14.0f):
                    (city.group==2?10.0f:(city.kind==1?10.5f:11.5f));

                // Horizontal S-curve: two cubic sections share the centre.
                const float mid_x=city.x;
                const float mid_z=city.z+row;
                add_curved_road(
                    {city.x-span,city.z+row+end_a},
                    {city.x-span*0.62f,city.z+row+bow_a},
                    {mid_x-span*0.18f,mid_z+bow_b*0.35f},
                    {mid_x,mid_z},width);
                add_curved_road(
                    {mid_x,mid_z},
                    {mid_x+span*0.18f,mid_z-bow_b*0.35f},
                    {city.x+span*0.62f,city.z+row-bow_a},
                    {city.x+span,city.z+row+end_b},width);

                // Vertical S-curve with an independent phase and amplitude.
                const float vertical_bow_a=std::cos(phase*0.77f+0.5f)*
                    city.spacing*0.46f;
                const float vertical_bow_b=std::sin(phase*0.69f-0.9f)*
                    city.spacing*0.41f;
                add_curved_road(
                    {city.x+column+end_b,city.z-span},
                    {city.x+column+vertical_bow_a,city.z-span*0.62f},
                    {city.x+column+vertical_bow_b*0.35f,city.z-span*0.18f},
                    {city.x+column,city.z},width);
                add_curved_road(
                    {city.x+column,city.z},
                    {city.x+column-vertical_bow_b*0.35f,city.z+span*0.18f},
                    {city.x+column-vertical_bow_a,city.z+span*0.62f},
                    {city.x+column+end_a,city.z+span},width);
            }

            // Offset diagonal boulevards add long sweeping routes through
            // neighbourhoods instead of leaving only rectangular blocks.
            const float diagonal_shift_a=std::sin(district_seed*0.17f)*
                city.spacing*1.7f;
            const float diagonal_shift_b=std::cos(district_seed*0.13f)*
                city.spacing*1.5f;
            const float diagonal_bend=city.spacing*
                (1.55f+0.38f*std::sin(district_seed));
            add_curved_road(
                {city.x-span,city.z-span*0.42f+diagonal_shift_a},
                {city.x-span*0.48f,city.z-span*0.95f+diagonal_bend},
                {city.x+span*0.42f,city.z+span*0.88f-diagonal_bend},
                {city.x+span,city.z+span*0.30f+diagonal_shift_b},12.5f);
            add_curved_road(
                {city.x-span*0.72f+diagonal_shift_b,city.z+span},
                {city.x-span*0.52f-diagonal_bend,city.z+span*0.40f},
                {city.x+span*0.68f+diagonal_bend,city.z-span*0.42f},
                {city.x+span*0.82f+diagonal_shift_a,city.z-span},12.0f);
            if(city.group==0 && city.section==0) {
                // Short curved connectors close the seams around the original
                // downtown core and its adjoining residential sections.
                add_curved_road({city.x-span,city.z},
                                {city.x-span-8.0f,city.z+3.0f},
                                {city.x-span-18.0f,city.z+3.0f},
                                {city.x-span-26.0f,city.z},13.0f);
                add_curved_road({city.x+span,city.z},
                                {city.x+span+8.0f,city.z-3.0f},
                                {city.x+span+18.0f,city.z-3.0f},
                                {city.x+span+26.0f,city.z},13.0f);
                add_curved_road({city.x-186.0f,city.z+span},
                                {city.x-194.0f,city.z+span+8.0f},
                                {city.x-206.0f,city.z+span+18.0f},
                                {city.x-214.0f,city.z+span+26.0f},13.0f);
                add_curved_road({city.x+186.0f,city.z+span},
                                {city.x+194.0f,city.z+span+8.0f},
                                {city.x+206.0f,city.z+span+18.0f},
                                {city.x+214.0f,city.z+span+26.0f},13.0f);

                const float bridge_z=river_z(city.x);
                add_curved_road({city.x,city.z+span*0.72f},
                                {city.x-95.0f,city.z+span*1.18f},
                                {city.x+115.0f,bridge_z-360.0f},
                                {city.x,bridge_z-145.0f},13.0f);
            }

            for(const RoadPath& road:road_paths)
                for(std::size_t i=0;i+1<road.points.size();++i)
                    all_streets.push_back({road.points[i][0],road.points[i][1],
                                           road.points[i+1][0],road.points[i+1][1],road.width});

            if(city.group==0 && city.section==0) {
                BuildDrivingLoop(road_paths, road_half, surface);
                for(const RoadPath& road:road_paths)
                    for(std::size_t i=0;i+1<road.points.size();++i)
                        spawn_roads.push_back({road.points[i][0],road.points[i][1],
                                               road.points[i+1][0],road.points[i+1][1],
                                               road.width});
            }

            // Build a coordinated junction from the two actual road splines.
            // Keep each junction's own road widths and approach directions;
            // never size every junction from the widest road in the district.
            struct Junction {
                std::array<float,2> position{};
                float radius = 0.0f;
                std::array<float,2> tangent_a{1.0f,0.0f};
                std::array<float,2> tangent_b{0.0f,1.0f};
                float width_a = 12.0f;
                float width_b = 12.0f;
            };
            std::vector<Junction> junctions;
            constexpr float min_crossing_sine=0.26f; // about 15 degrees
            for(std::size_t ra=0;ra<road_paths.size();++ra) {
                for(std::size_t rb=ra+1;rb<road_paths.size();++rb) {
                    const auto& pa=road_paths[ra];
                    const auto& pb=road_paths[rb];
                    for(std::size_t ia=0;ia+1<pa.points.size();++ia) {
                        const auto& a=pa.points[ia];
                        const auto& b=pa.points[ia+1];
                        const float rx=b[0]-a[0], rz=b[1]-a[1];
                        const float rlen=std::sqrt(rx*rx+rz*rz);
                        if(rlen<0.001f) continue;
                        for(std::size_t ib=0;ib+1<pb.points.size();++ib) {
                            const auto& d0=pb.points[ib];
                            const auto& d1=pb.points[ib+1];
                            const float sx=d1[0]-d0[0], sz=d1[1]-d0[1];
                            const float slen=std::sqrt(sx*sx+sz*sz);
                            if(slen<0.001f) continue;
                            const float denominator=rx*sz-rz*sx;
                            if(std::abs(denominator)<min_crossing_sine*rlen*slen) continue;
                            const float qx=d0[0]-a[0], qz=d0[1]-a[1];
                            const float t=(qx*sz-qz*sx)/denominator;
                            const float u=(qx*rz-qz*rx)/denominator;
                            if(t< -0.002f||t>1.002f||u< -0.002f||u>1.002f) continue;
                            const std::array<float,2> hit{a[0]+t*rx,a[1]+t*rz};
                            auto found=std::find_if(junctions.begin(),junctions.end(),
                                [&](const Junction& j) {
                                    const float dx=j.position[0]-hit[0];
                                    const float dz=j.position[1]-hit[1];
                                    return dx*dx+dz*dz<36.0f;
                                });
                            const float local_radius=0.5f*std::max(pa.width,pb.width)+4.0f;
                            if(found==junctions.end()) {
                                Junction j{};
                                j.position=hit;
                                j.radius=local_radius;
                                j.tangent_a={rx/rlen,rz/rlen};
                                j.tangent_b={sx/slen,sz/slen};
                                j.width_a=pa.width;
                                j.width_b=pb.width;
                                junctions.push_back(j);
                            } else {
                                found->radius=std::max(found->radius,local_radius);
                            }
                        }
                    }
                }
            }

            // Clip every road, sidewalk, curb, lane record and marking
            // against the same junction stop zones. This prevents ribbons
            // and painted lines from continuing through an intersection.
            const auto inside_junction=[&](float x,float z,float extra=1.8f) {
                for(const Junction& j:junctions) {
                    const float dx=x-j.position[0],dz=z-j.position[1];
                    const float stop=j.radius+extra;
                    if(dx*dx+dz*dz<stop*stop) return true;
                }
                return false;
            };
            std::vector<std::array<float,4>> road_bounds;
            for(const RoadPath& road:road_paths) {
                std::array<float,4> box{road.points[0][0],road.points[0][1],
                                        road.points[0][0],road.points[0][1]};
                for(const auto& p:road.points) {
                    box={std::min(box[0],p[0]),std::min(box[1],p[1]),
                         std::max(box[2],p[0]),std::max(box[3],p[1])};
                }
                road_bounds.push_back(box);
            }
            const auto on_crossing_road=[&](const RoadPath& self,float x,float z,
                                            float tx,float tz,float margin) {
                for(std::size_t r=0;r<road_paths.size();++r) {
                    const RoadPath& other=road_paths[r];
                    if(other.id==self.id) continue;
                    const float reach=other.width*0.5f+margin;
                    const auto& box=road_bounds[r];
                    if(x<box[0]-reach||x>box[2]+reach||z<box[1]-reach||z>box[3]+reach) continue;
                    for(std::size_t i=0;i+1<other.points.size();++i) {
                        const auto& a=other.points[i];
                        const auto& b=other.points[i+1];
                        if(std::min(a[0],b[0])>x+reach||std::max(a[0],b[0])<x-reach||
                           std::min(a[1],b[1])>z+reach||std::max(a[1],b[1])<z-reach) continue;
                        const float dx=b[0]-a[0],dz=b[1]-a[1];
                        const float len2=std::max(dx*dx+dz*dz,0.0001f);
                        // Ignore the continuation of the same street.
                        if(std::abs(tx*dz-tz*dx)<min_crossing_sine*std::sqrt(len2)) continue;
                        const float t=std::clamp(((x-a[0])*dx+(z-a[1])*dz)/len2,0.0f,1.0f);
                        const float ex=x-a[0]-t*dx,ez=z-a[1]-t*dz;
                        if(ex*ex+ez*ez<reach*reach) return true;
                    }
                }
                return false;
            };
            for(const RoadPath& path:road_paths) {
                const float half_width=path.width*0.5f;
                const auto point_y=[&](const std::array<float,2>& p) {
                    return surface(p[0],p[1])+0.82f;
                };
                for(std::size_t i=0;i+1<path.points.size();++i) {
                    const auto& a=path.points[i];
                    const auto& b=path.points[i+1];
                    const float mid_x=(a[0]+b[0])*0.5f;
                    const float mid_z=(a[1]+b[1])*0.5f;
                    const float dx=b[0]-a[0], dz=b[1]-a[1];
                    const float length=std::max(std::sqrt(dx*dx+dz*dz),0.001f);
                    const float tx=dx/length, tz=dz/length;
                    const float nx=-tz, nz=tx;
                    const float y0=point_y(a), y1=point_y(b);
                    const float overlap=0.12f;
                    add_quad({a[0]+nx*half_width-tx*overlap,y0,a[1]+nz*half_width-tz*overlap},
                             {b[0]+nx*half_width+tx*overlap,y1,b[1]+nz*half_width+tz*overlap},
                             {b[0]-nx*half_width+tx*overlap,y1,b[1]-nz*half_width+tz*overlap},
                             {a[0]-nx*half_width-tx*overlap,y0,a[1]-nz*half_width-tz*overlap},
                             asphalt);
                    // Traffic lanes keep their original junction stop zones.
                    if(!inside_junction(mid_x,mid_z,2.2f))
                    for(int direction=0;direction<2;++direction) {
                        const float sign=direction==0?1.0f:-1.0f;
                        const float lane_offset=sign*path.width*0.25f;
                        RoadLaneSegment lane{};
                        const std::array<float,3> lane_a{a[0]+nx*lane_offset,y0+0.035f,a[1]+nz*lane_offset};
                        const std::array<float,3> lane_b{b[0]+nx*lane_offset,y1+0.035f,b[1]+nz*lane_offset};
                        lane.start=direction==0?lane_a:lane_b;
                        lane.end=direction==0?lane_b:lane_a;
                        lane.tangent={tx*sign,0.0f,tz*sign};
                        lane.width=std::min(3.5f,path.width*0.25f);
                        lane.speed_limit_mps=city.group==0?13.9f:(city.group==3?16.7f:15.3f);
                        lane.road_id=path.id;
                        lane.direction=static_cast<std::uint8_t>(direction);
                        road_lane_segments.push_back(lane);
                    }
                    // Work out which paint, curb and sidewalk strips are clear
                    // along this segment. Near junctions it is tested in short
                    // steps, and equal neighbouring steps are merged into one
                    // quad so the geometry stays small.
                    const float edge_offset=half_width-0.62f;
                    const auto along=[&](float f) {
                        return std::array<float,2>{a[0]+dx*f,a[1]+dz*f};
                    };
                    const auto clear_mask=[&](const std::array<float,2>& m) {
                        unsigned mask=0;
                        const bool paint=!inside_junction(m[0],m[1],4.4f);
                        const auto clear=[&](float off,float margin) {
                            return !on_crossing_road(path,m[0]+nx*off,m[1]+nz*off,tx,tz,margin);
                        };
                        for(int k=0;k<2;++k) {
                            const float side=k==0?-1.0f:1.0f;
                            if(clear(side*(half_width+1.31f),1.15f)) mask|=1u<<k;
                            if(clear(side*(half_width+0.08f),0.16f)) mask|=4u<<k;
                            if(paint && clear(side*edge_offset,0.1f)) mask|=16u<<k;
                        }
                        if(paint && (i%8)<4 && clear(0.0f,0.1f)) mask|=64u;
                        return mask;
                    };
                    const int pieces=inside_junction(mid_x,mid_z,length+half_width+8.0f)
                        ?std::max(1,static_cast<int>(std::ceil(length/0.75f))):1;
                    int first=0;
                    unsigned mask=clear_mask(along(0.5f/pieces));
                    for(int piece=1;piece<=pieces;++piece) {
                        const unsigned next=piece<pieces
                            ?clear_mask(along((piece+0.5f)/pieces)):~0u;
                        if(next==mask) continue;
                        const auto p0=along(static_cast<float>(first)/pieces);
                        const auto p1=along(static_cast<float>(piece)/pieces);
                        const float h0=point_y(p0),h1=point_y(p1);
                        // A strip between two lateral offsets, lifted above the road.
                        const auto strip=[&](float from,float to,float lift,float extend,
                                             const std::array<float,3>& colour) {
                            const float ex=tx*extend,ez=tz*extend;
                            // Corner order sets the lighting normal: the larger
                            // offset must come first so the strip faces up.
                            if(from<to) std::swap(from,to);
                            add_quad({p0[0]+nx*from-ex,h0+lift,p0[1]+nz*from-ez},
                                     {p1[0]+nx*from+ex,h1+lift,p1[1]+nz*from+ez},
                                     {p1[0]+nx*to+ex,h1+lift,p1[1]+nz*to+ez},
                                     {p0[0]+nx*to-ex,h0+lift,p0[1]+nz*to-ez},colour);
                        };
                        for(int k=0;k<2;++k) {
                            const float side=k==0?-1.0f:1.0f;
                            if(mask&(1u<<k))
                                strip(side*(half_width+0.18f),side*(half_width+2.45f),
                                      0.105f,0.12f,{0.35f,0.34f,0.31f});
                            if(mask&(4u<<k))
                                strip(side*(half_width-0.05f),side*(half_width+0.22f),
                                      0.09f,0.0f,{0.42f,0.41f,0.38f});
                            if(mask&(16u<<k))
                                strip(side*edge_offset+0.065f,side*edge_offset-0.065f,
                                      0.045f,0.0f,{0.58f,0.58f,0.53f});
                        }
                        if(mask&64u) strip(0.065f,-0.065f,0.05f,0.0f,{0.62f,0.46f,0.12f});
                        first=piece;
                        mask=next;
                    }
                }
                // Place streetlights only on unobstructed road sections.
                for(int sample=16;sample<80;sample+=32) {
                    const auto& p=path.points[static_cast<std::size_t>(sample)];
                    if(inside_junction(p[0],p[1],half_width+8.0f)) continue;
                    const auto& before=path.points[static_cast<std::size_t>(sample-1)];
                    const auto& after=path.points[static_cast<std::size_t>(sample+1)];
                    const float dx=after[0]-before[0],dz=after[1]-before[1];
                    const float inv=1.0f/std::max(std::sqrt(dx*dx+dz*dz),0.001f);
                    const float nx=-dz*inv,nz=dx*inv;
                    const float base_y=point_y(p)+0.12f;
                    for(float side:{-1.0f,1.0f}) {
                        const float lx=p[0]+nx*side*(half_width+3.1f);
                        const float lz=p[1]+nz*side*(half_width+3.1f);
                        if(on_crossing_road(path,lx,lz,-nz,nx,0.6f)) continue;
                        const float pole_top=base_y+5.8f;
                        const std::array<float,3> pole{0.20f,0.21f,0.22f};
                        add_quad({lx-0.075f,base_y,lz},{lx+0.075f,base_y,lz},
                                 {lx+0.075f,pole_top,lz},{lx-0.075f,pole_top,lz},pole);
                        add_quad({lx,base_y,lz-0.075f},{lx,base_y,lz+0.075f},
                                 {lx,pole_top,lz+0.075f},{lx,pole_top,lz-0.075f},pole);
                        const float arm_x=p[0]-nx*side*0.8f,arm_z=p[1]-nz*side*0.8f;
                        add_quad({lx,pole_top-0.12f,lz},{arm_x,pole_top-0.12f,arm_z},
                                 {arm_x,pole_top+0.04f,arm_z},{lx,pole_top+0.04f,lz},
                                 {0.20f,0.21f,0.22f});
                        add_emissive_quad({arm_x-0.42f,pole_top-0.05f,arm_z-0.22f},
                                          {arm_x+0.42f,pole_top-0.05f,arm_z-0.22f},
                                          {arm_x+0.42f,pole_top+0.10f,arm_z+0.22f},
                                          {arm_x-0.42f,pole_top+0.10f,arm_z+0.22f},
                                          {0.95f,0.83f,0.58f},0.0f);
                    }
                }
                const auto add_cap=[&](const std::array<float,2>& center) {
                    const float y=point_y(center)+0.012f;
                    const std::uint32_t base=static_cast<std::uint32_t>(vertices.size());
                    vertices.push_back({{center[0],y,center[1]},{asphalt[0],asphalt[1],asphalt[2]}});
                    constexpr int cap_steps=20;
                    for(int k=0;k<=cap_steps;++k) {
                        const float angle=2.0f*pi*k/cap_steps;
                        vertices.push_back({{center[0]+std::cos(angle)*half_width,y,
                                             center[1]+std::sin(angle)*half_width},
                                            {asphalt[0],asphalt[1],asphalt[2]}});
                    }
                    for(int k=0;k<cap_steps;++k)
                        indices.insert(indices.end(),{base,base+2u+static_cast<std::uint32_t>(k),
                                                       base+1u+static_cast<std::uint32_t>(k)});
                };
                add_cap(path.points.front());
                add_cap(path.points.back());
            }

            for(std::size_t junction_index=0;junction_index<junctions.size();++junction_index) {
                const Junction& junction=junctions[junction_index];
                const float jx=junction.position[0], jz=junction.position[1];
                const float radius=junction.radius;
                // Concentric rings sample the terrain so the apron sits flush
                // with the road ribbons on slopes.
                constexpr int steps=24;
                constexpr int rings=2;
                const auto apron_point=[&](int ring,int k) {
                    const float r=radius*ring/rings;
                    const float angle=2.0f*pi*k/steps;
                    const float x=jx+std::cos(angle)*r,z=jz+std::sin(angle)*r;
                    return std::array<float,3>{x,surface(x,z)+0.85f,z};
                };
                for(int ring=0;ring<rings;++ring)
                    for(int k=0;k<steps;++k)
                        add_quad(apron_point(ring,k),apron_point(ring,k+1),
                                 apron_point(ring+1,k+1),apron_point(ring+1,k),asphalt);

                // Crosswalks follow each road's own heading, so curved and
                // diagonal streets no longer receive axis-aligned markings.
                const auto add_oriented_crosswalk=[&](const std::array<float,2>& tangent,
                                                       float road_width) {
                    const float tx=tangent[0], tz=tangent[1];
                    const float nx=-tz, nz=tx;
                    const float usable=std::max(road_width-2.4f,5.0f);
                    for(float side:{-1.0f,1.0f}) {
                        const float cx=jx+tx*side*(radius+2.4f);
                        const float cz=jz+tz*side*(radius+2.4f);
                        // Skip arms that would paint over another street or
                        // a neighbouring junction.
                        RoadPath probe{};
                        probe.id=std::numeric_limits<std::uint32_t>::max();
                        bool blocked=false;
                        for(float across:{-usable*0.5f,0.0f,usable*0.5f}) {
                            const float px=cx+nx*across,pz=cz+nz*across;
                            blocked=blocked||on_crossing_road(probe,px,pz,tx,tz,1.0f);
                            for(std::size_t other=0;other<junctions.size();++other) {
                                if(other==junction_index) continue;
                                const float ex=px-junctions[other].position[0];
                                const float ez=pz-junctions[other].position[1];
                                const float r=junctions[other].radius;
                                blocked=blocked||ex*ex+ez*ez<r*r;
                            }
                        }
                        if(blocked) continue;
                        for(int stripe=0;stripe<6;++stripe) {
                            const float across=-usable*0.5f+
                                (static_cast<float>(stripe)+0.5f)*usable/6.0f;
                            const float along=1.35f;
                            const float ax=cx+nx*(across-0.34f);
                            const float az=cz+nz*(across-0.34f);
                            const float bx=cx+nx*(across+0.34f);
                            const float bz=cz+nz*(across+0.34f);
                            const auto paint_point=[&](float x,float z) {
                                return std::array<float,3>{x,surface(x,z)+0.92f,z};
                            };
                            add_quad(paint_point(ax-tx*along,az-tz*along),
                                     paint_point(bx-tx*along,bz-tz*along),
                                     paint_point(bx+tx*along,bz+tz*along),
                                     paint_point(ax+tx*along,az+tz*along),
                                     {0.62f,0.62f,0.58f});
                        }
                    }
                };
                add_oriented_crosswalk(junction.tangent_a,junction.width_a);
                add_oriented_crosswalk(junction.tangent_b,junction.width_b);

                // Signals are concentrated at major junctions rather than
                // scattered randomly across minor residential crossings.
                const auto add_signal_unit=[&](float sx,float sz,float phase_group) {
                    const float ground=terrain_height(sx,sz)+0.15f;
                    const float top=ground+4.75f;
                    const std::array<float,3> pole{0.18f,0.19f,0.20f};
                    add_quad({sx-0.09f,ground,sz},{sx+0.09f,ground,sz},
                             {sx+0.09f,top,sz},{sx-0.09f,top,sz},pole);
                    add_quad({sx,ground,sz-0.09f},{sx,ground,sz+0.09f},
                             {sx,top,sz+0.09f},{sx,top,sz-0.09f},pole);
                    const float head_y=ground+3.25f, head_z=sz-0.32f;
                    add_quad({sx-0.30f,head_y,head_z},{sx+0.30f,head_y,head_z},
                             {sx+0.30f,head_y+1.18f,head_z},
                             {sx-0.30f,head_y+1.18f,head_z},{0.075f,0.08f,0.085f});
                    const std::array<std::array<float,3>,3> lights{{
                        {{0.95f,0.055f,0.035f}},{{0.98f,0.56f,0.045f}},
                        {{0.06f,0.78f,0.20f}}
                    }};
                    for(int lamp=0;lamp<3;++lamp) {
                        const float ly=head_y+0.13f+static_cast<float>(2-lamp)*0.36f;
                        add_emissive_quad({sx-0.19f,ly,head_z-0.025f},
                                          {sx+0.19f,ly,head_z-0.025f},
                                          {sx+0.19f,ly+0.27f,head_z-0.025f},
                                          {sx-0.19f,ly+0.27f,head_z-0.025f},
                                          lights[static_cast<std::size_t>(lamp)],phase_group);
                    }
                };
                const bool major_junction=std::max(junction.width_a,junction.width_b)>=13.0f;
                if(major_junction && (junction_index%3u)==0u) {
                    const auto& t=junction.tangent_a;
                    const float nx=-t[1], nz=t[0];
                    add_signal_unit(jx+t[0]*(radius+1.5f)+nx*(radius+1.5f),
                                    jz+t[1]*(radius+1.5f)+nz*(radius+1.5f),0.75f);
                    add_signal_unit(jx-t[0]*(radius+1.5f)-nx*(radius+1.5f),
                                    jz-t[1]*(radius+1.5f)-nz*(radius+1.5f),1.0f);
                }
            }
            // Road-aware landmark placement. Candidates are block-centres,
            // then checked against every sampled road segment including its
            // sidewalk clearance. A blocked candidate is skipped, never
            // allowed to place a tower over a carriageway.
            // Signed clearance from the nearest actual road edge. Width is
            // evaluated per road; never combine one road's distance with an
            // unrelated road's maximum width.
            const auto road_clearance=[&](float x,float z) {
                float clearance=std::numeric_limits<float>::max();
                for(const RoadPath& road:road_paths) {
                    for(std::size_t i=0;i+1<road.points.size();++i) {
                        const auto& a=road.points[i];
                        const auto& b=road.points[i+1];
                        const float dx=b[0]-a[0],dz=b[1]-a[1];
                        const float denom=std::max(dx*dx+dz*dz,0.0001f);
                        const float t=std::clamp(((x-a[0])*dx+(z-a[1])*dz)/denom,
                                                 0.0f,1.0f);
                        const float px=a[0]+t*dx,pz=a[1]+t*dz;
                        const float ex=x-px,ez=z-pz;
                        clearance=std::min(clearance,std::sqrt(ex*ex+ez*ez)-
                                           road.width*0.5f-3.0f);
                    }
                }
                return clearance;
            };
            const auto find_safe_building_site=[&](float x,float z,float radius,
                float spacing,float& out_x,float& out_z) {
                const float required=radius+2.0f;
                if(road_clearance(x,z)>=required) {
                    out_x=x; out_z=z; return true;
                }
                constexpr std::array<std::array<float,2>,8> offsets{{
                    {{0.5f,0.5f}},{{0.5f,-0.5f}},{{-0.5f,0.5f}},{{-0.5f,-0.5f}},
                    {{0.35f,0.5f}},{{-0.35f,0.5f}},{{0.5f,0.35f}},{{0.5f,-0.35f}}
                }};
                for(const auto& offset:offsets) {
                    const float candidate_x=x+offset[0]*spacing;
                    const float candidate_z=z+offset[1]*spacing;
                    if(road_clearance(candidate_x,candidate_z)>=required) {
                        out_x=candidate_x; out_z=candidate_z; return true;
                    }
                }
                return false;
            };
            const auto is_extra_tower_cell=[&](int gx,int gz) {
                if(city.group==0 && city.section==0) {
                    constexpr std::array<std::array<int,2>,7> cells{{
                        {{-6,-5}},{{-3,-6}},{{1,-6}},{{5,-4}},
                        {{-6,2}},{{-2,5}},{{4,5}}
                    }};
                    return std::any_of(cells.begin(),cells.end(),
                        [&](const auto& p){return p[0]==gx&&p[1]==gz;});
                }
                if(city.group==1 && city.section==0) {
                    constexpr std::array<std::array<int,2>,6> cells{{
                        {{-3,-3}},{{0,-4}},{{3,-2}},{{-3,2}},{{0,3}},{{3,3}}
                    }};
                    return std::any_of(cells.begin(),cells.end(),
                        [&](const auto& p){return p[0]==gx&&p[1]==gz;});
                }
                if(city.group==3 && city.section==0) {
                    constexpr std::array<std::array<int,2>,7> cells{{
                        {{-5,-5}},{{-2,-6}},{{2,-6}},{{5,-4}},
                        {{-5,2}},{{-1,5}},{{4,5}}
                    }};
                    return std::any_of(cells.begin(),cells.end(),
                        [&](const auto& p){return p[0]==gx&&p[1]==gz;});
                }
                return false;
            };
            std::vector<std::array<float,3>> footprints;
            for(int gz=-half;gz<=half;++gz) {
                for(int gx=-half;gx<=half;++gx) {
                    const bool downtown=city.section==0 && city.group!=2;
                    if(downtown && ((gz==0 && (gx==0||std::abs(gx)==2)) ||
                                    (gx==0 && std::abs(gz)==2))) {
                        const float dx0=city.x+gx*city.spacing,dz0=city.z+gz*city.spacing;
                        const float tw=city.group==3?23.0f:20.0f;
                        float bx=dx0,bz=dz0;
                        if(find_safe_building_site(dx0,dz0,0.7072f*tw+4.0f,
                                                   city.spacing,bx,bz))
                            footprints.push_back({bx,bz,0.6f*tw+2.0f});
                    }
                    if(is_extra_tower_cell(gx,gz))
                        footprints.push_back({city.x+(gx+0.5f)*city.spacing,
                                              city.z+(gz+0.5f)*city.spacing,13.0f});
                }
            }
            constexpr int chunk_lots=4;
            for(int gz0=-half;gz0<=half;gz0+=chunk_lots) {
                for(int gx0=-half;gx0<=half;gx0+=chunk_lots) {
                    CityChunkDraw chunk{};
                    chunk.center={
                        city.x+(static_cast<float>(gx0)+1.5f)*city.spacing,
                        48.0f,
                        city.z+(static_cast<float>(gz0)+1.5f)*city.spacing
                    };
                    const float half_extent=2.65f*city.spacing;
                    chunk.radius=std::sqrt(2.0f*half_extent*half_extent+145.0f*145.0f)+25.0f;
                    chunk.first_all=static_cast<std::uint32_t>(building_instances.size());
                    std::vector<InstanceData> far_instances;

                    for(int gz=gz0;gz<std::min(gz0+chunk_lots,half+1);++gz) {
                        for(int gx=gx0;gx<std::min(gx0+chunk_lots,half+1);++gx) {
                            const bool skyline_lot =
                                ((city.group==0 && city.section==0) ||
                                 (city.group==1 && city.section==0) ||
                                 (city.group==3 && city.section==0)) &&
                                ((gx==0 && gz==0) || (gx==2 && gz==0) ||
                                 (gx==-2 && gz==0) || (gx==0 && gz==2) ||
                                 (gx==0 && gz==-2));
                            if(city.kind==0 && std::abs(gx)<=1 &&
                               std::abs(gz)<=1 && !skyline_lot) continue;

                            // Five purpose-built skyline buildings anchor each
                            // major city. Coral Bay (group 2) deliberately stays
                            // low-rise and coastal.
                            if(skyline_lot) {
                                const int slot=(gx==0 && gz==0)?0:
                                    ((gx==2 && gz==0)?1:
                                     ((gx==-2 && gz==0)?2:
                                      ((gx==0 && gz==2)?3:4)));
                                const bool union_depository=city.group==3 && slot==0;
                                const float desired_x=city.x+static_cast<float>(gx)*city.spacing;
                                const float desired_z=city.z+static_cast<float>(gz)*city.spacing;
                                // Validate the ACTUAL tower footprint. The old
                                // code accidentally used the preceding house's
                                // width/depth here, allowing large towers to
                                // pass a clearance test that was too small.
                                const float width=union_depository?30.0f:
                                    (city.group==3?23.0f:20.0f);
                                const float depth=union_depository?28.0f:
                                    (city.group==3?22.0f:20.0f);
                                const float footprint_radius=
                                    0.5f*std::sqrt(width*width+depth*depth);
                                float bx=desired_x,bz=desired_z;
                                if(!find_safe_building_site(desired_x,desired_z,
                                    footprint_radius+4.0f,city.spacing,bx,bz)) continue;
                                if(deck_clearance(bx,bz,footprint_radius)<1.0e8f) continue;
                                const float ground=terrain_height(bx,bz)+0.45f;
                                const float height=union_depository?118.0f:
                                    (city.group==3?66.0f+slot*5.5f:
                                     (city.group==0?48.0f+slot*6.0f:42.0f+slot*5.0f));
                                const std::array<float,3> tower_colour=
                                    union_depository?std::array<float,3>{0.54f,0.55f,0.53f}:
                                    (city.group==1?std::array<float,3>{0.48f,0.61f,0.66f}:
                                     std::array<float,3>{0.48f,0.57f,0.62f});
                                const auto add_tower_section=[&](float center_y,
                                    float section_height,float section_width,
                                    float section_depth,
                                    const std::array<float,3>& colour) {
                                    const InstanceData section=make_instance(
                                        bx,center_y,bz,section_width,section_height,
                                        section_depth,colour,0.0f);
                                    building_instances.push_back(section);
                                    far_instances.push_back(section);
                                };
                                add_tower_section(ground+height*0.5f,height,width,depth,
                                                  tower_colour);

                                // Art-deco setbacks and a crown distinguish the
                                // Union Depository from the other glass towers.
                                if(union_depository) {
                                    add_tower_section(ground+height+5.0f,10.0f,
                                                      width*0.78f,depth*0.78f,
                                                      {0.61f,0.60f,0.55f});
                                    add_tower_section(ground+height+10.5f,1.0f,
                                                      width*0.48f,depth*0.48f,
                                                      {0.72f,0.68f,0.56f});
                                    add_tower_section(ground+height+15.0f,8.0f,
                                                      5.0f,5.0f,
                                                      {0.66f,0.64f,0.58f});
                                } else {
                                    add_tower_section(ground+height+1.4f,2.8f,
                                                      width*0.72f,depth*0.72f,
                                                      {0.66f,0.70f,0.70f});
                                }

                                // Repeated pale-blue window bands on all four
                                // elevations give the towers readable floor lines.
                                const std::array<float,3> glass=
                                    union_depository?std::array<float,3>{0.28f,0.43f,0.48f}:
                                    std::array<float,3>{0.30f,0.52f,0.59f};
                                const int floors=std::max(8,static_cast<int>(height/4.0f));
                                for(int floor=1;floor<floors;++floor) {
                                    const float y=ground+height*floor/floors;
                                    const float band=0.72f;
                                    add_quad({bx-width*0.5f+0.8f,y,bz-depth*0.5f-0.035f},
                                             {bx+width*0.5f-0.8f,y,bz-depth*0.5f-0.035f},
                                             {bx+width*0.5f-0.8f,y+band,bz-depth*0.5f-0.035f},
                                             {bx-width*0.5f+0.8f,y+band,bz-depth*0.5f-0.035f},glass);
                                    add_quad({bx+width*0.5f+0.035f,y,bz-depth*0.5f+0.8f},
                                             {bx+width*0.5f+0.035f,y,bz+depth*0.5f-0.8f},
                                             {bx+width*0.5f+0.035f,y+band,bz+depth*0.5f-0.8f},
                                             {bx+width*0.5f+0.035f,y+band,bz-depth*0.5f+0.8f},glass);
                                    add_quad({bx+width*0.5f-0.8f,y,bz+depth*0.5f+0.035f},
                                             {bx-width*0.5f+0.8f,y,bz+depth*0.5f+0.035f},
                                             {bx-width*0.5f+0.8f,y+band,bz+depth*0.5f+0.035f},
                                             {bx+width*0.5f-0.8f,y+band,bz+depth*0.5f+0.035f},glass);
                                    add_quad({bx-width*0.5f-0.035f,y,bz+depth*0.5f-0.8f},
                                             {bx-width*0.5f-0.035f,y,bz-depth*0.5f+0.8f},
                                             {bx-width*0.5f-0.035f,y+band,bz-depth*0.5f+0.8f},
                                             {bx-width*0.5f-0.035f,y+band,bz+depth*0.5f-0.8f},glass);
                                }
                                if(union_depository) {
                                    // A bright crown cap makes the landmark
                                    // silhouette easy to pick out over downtown.
                                    add_quad({bx-width*0.25f,ground+height+15.2f,bz-depth*0.25f},
                                             {bx+width*0.25f,ground+height+15.2f,bz-depth*0.25f},
                                             {bx+width*0.25f,ground+height+15.2f,bz+depth*0.25f},
                                             {bx-width*0.25f,ground+height+15.2f,bz+depth*0.25f},
                                             {0.76f,0.69f,0.48f});
                                }
                            }

                            // Twenty additional mid/high-rise buildings:
                            // 7 Solstice, 6 Port Aurora and 7 Grand Leonida.
                            // The road-clearance guard is the placement blocker.
                            if(is_extra_tower_cell(gx,gz)) {
                                const float bx=city.x+(static_cast<float>(gx)+0.5f)*city.spacing;
                                const float bz=city.z+(static_cast<float>(gz)+0.5f)*city.spacing;
                                const float footprint=18.0f;
                                const float required_clearance=
                                    0.7072f*footprint+5.0f;
                                if(road_clearance(bx,bz)>=required_clearance &&
                                   deck_clearance(bx,bz,14.0f)>1.0e8f) {
                                    const float ground=terrain_height(bx,bz)+0.5f;
                                    const float seed=std::sin(gx*17.17f+gz*41.31f+
                                        city.group*9.7f);
                                    const float variation=seed-std::floor(seed);
                                    const float height=34.0f+variation*31.0f;
                                    const float width=17.0f+variation*4.0f;
                                    const float depth=16.0f+(1.0f-variation)*4.0f;
                                    const std::array<float,3> facade=
                                        city.group==1?std::array<float,3>{0.55f,0.64f,0.66f}:
                                        (city.group==3?std::array<float,3>{0.48f,0.57f,0.62f}:
                                         std::array<float,3>{0.57f,0.63f,0.64f});
                                    const InstanceData tower=make_instance(
                                        bx,ground+height*0.5f,bz,width,height,depth,facade,0.0f);
                                    building_instances.push_back(tower);
                                    far_instances.push_back(tower);
                                    const std::array<float,3> glass{0.25f,0.43f,0.49f};
                                    const int floors=std::max(8,static_cast<int>(height/3.8f));
                                    for(int floor=1;floor<floors;++floor) {
                                        const float y=ground+height*floor/floors;
                                        const float band=0.58f;
                                        add_quad({bx-width*0.5f+0.65f,y,bz-depth*0.5f-0.04f},
                                                 {bx+width*0.5f-0.65f,y,bz-depth*0.5f-0.04f},
                                                 {bx+width*0.5f-0.65f,y+band,bz-depth*0.5f-0.04f},
                                                 {bx-width*0.5f+0.65f,y+band,bz-depth*0.5f-0.04f},glass);
                                        add_quad({bx+width*0.5f+0.04f,y,bz-depth*0.5f+0.65f},
                                                 {bx+width*0.5f+0.04f,y,bz+depth*0.5f-0.65f},
                                                 {bx+width*0.5f+0.04f,y+band,bz+depth*0.5f-0.65f},
                                                 {bx+width*0.5f+0.04f,y+band,bz-depth*0.5f+0.65f},glass);
                                    }
                                    const std::array<float,3> roof{0.68f,0.70f,0.68f};
                                    add_quad({bx-width*0.43f,ground+height+0.15f,bz-depth*0.43f},
                                             {bx+width*0.43f,ground+height+0.15f,bz-depth*0.43f},
                                             {bx+width*0.43f,ground+height+0.15f,bz+depth*0.43f},
                                             {bx-width*0.43f,ground+height+0.15f,bz+depth*0.43f},roof);
                                }
                            }

                            // Paved ground: city blocks are concrete, not lawn.
                            {
                                constexpr int tiles=4;
                                const float tile=city.spacing/tiles;
                                const float x0=city.x+(gx-0.5f)*city.spacing;
                                const float z0=city.z+(gz-0.5f)*city.spacing;
                                const auto paving=[&](float x,float z) {
                                    return std::array<float,3>{x,terrain_height(x,z)+0.5f,z};
                                };
                                for(int i=0;i<tiles;++i)
                                    for(int j=0;j<tiles;++j) {
                                        const float px=x0+i*tile,pz=z0+j*tile;
                                        add_quad(paving(px,pz),paving(px,pz+tile),
                                                 paving(px+tile,pz+tile),paving(px+tile,pz),
                                                 {0.27f,0.27f,0.26f});
                                    }
                            }

                            // Dense street-wall infill: fill every lot that
                            // clears the roads, facing the nearest street.
                            constexpr int lots=4;
                            const float lot=city.spacing/lots;
                            for(int i=0;i<lots;++i)
                            for(int j=0;j<lots;++j) {
                                const float x=city.x+(gx-0.5f)*city.spacing+(i+0.5f)*lot;
                                const float z=city.z+(gz-0.5f)*city.spacing+(j+0.5f)*lot;
                                const float seed=std::sin(x*12.9898f+z*78.233f)*437.5453f;
                                const float v=seed-std::floor(seed);
                                const float seed2=std::sin(x*39.346f+z*11.135f)*231.17f;
                                const float v2=seed2-std::floor(seed2);
                                // Keep the spawn point open.
                                if(x*x+z*z<24.0f*24.0f) continue;

                                float nearest=std::numeric_limits<float>::max();
                                float clearance=nearest,yaw=0.0f;
                                for(const RoadPath& road:road_paths) {
                                    for(std::size_t k=0;k+1<road.points.size();++k) {
                                        const auto& p0=road.points[k];
                                        const auto& p1=road.points[k+1];
                                        const float dx=p1[0]-p0[0],dz=p1[1]-p0[1];
                                        const float len2=std::max(dx*dx+dz*dz,0.0001f);
                                        const float t=std::clamp(((x-p0[0])*dx+(z-p0[1])*dz)/len2,0.0f,1.0f);
                                        const float ex=x-p0[0]-t*dx,ez=z-p0[1]-t*dz;
                                        const float d2=ex*ex+ez*ez;
                                        const float edge=road.width*0.5f+3.0f;
                                        if(d2>=(clearance+edge)*(clearance+edge) && d2>=nearest) continue;
                                        const float d=std::sqrt(d2);
                                        clearance=std::min(clearance,d-edge);
                                        if(d2<nearest) {
                                            nearest=d2;
                                            yaw=std::atan2(-dz,dx);
                                        }
                                    }
                                }
                                // Largest square footprint that fits this lot.
                                const float size=std::min({lot-1.0f+v2*2.0f,
                                                           clearance*1.38f,17.0f});
                                if(size<7.0f) continue;

                                const float radius=size*0.5f;
                                bool taken=false;
                                for(const auto& f:footprints) {
                                    const float dx=x-f[0],dz=z-f[1],gap=radius+f[2]+0.3f;
                                    if(dx*dx+dz*dz<gap*gap) { taken=true; break; }
                                }
                                if(taken) continue;
                                footprints.push_back({x,z,radius});

                                // Taller toward the district centre.
                                const float core=std::clamp(1.0f-
                                    std::sqrt(static_cast<float>(gx*gx+gz*gz))/
                                    std::max(half,1),0.0f,1.0f);
                                float height=8.0f+v*12.0f;
                                if(city.group==2) height=7.0f+v*9.0f;
                                else if(city.kind==0) height+=core*(18.0f+v2*v2*55.0f);
                                else height+=core*v2*14.0f;
                                const float deck=deck_clearance(x,z,size*0.72f);
                                if(deck<1.0e8f) { // small buildings under bridges
                                    height=std::min(height,deck-7.5f);
                                    if(height<3.5f) continue;
                                }

                                const std::array<std::array<float,3>,7> facades{{
                                    {{0.62f,0.34f,0.25f}},{{0.74f,0.66f,0.52f}},
                                    {{0.55f,0.57f,0.60f}},{{0.80f,0.77f,0.70f}},
                                    {{0.36f,0.46f,0.56f}},{{0.70f,0.52f,0.38f}},
                                    {{0.45f,0.40f,0.37f}}
                                }};
                                const auto facade=facades[static_cast<std::size_t>(
                                    v*97.0f+city.kind)%facades.size()];
                                const float ground=terrain_height(x,z)+0.4f;
                                const auto add_box=[&](float y,float h,float w,
                                    const std::array<float,3>& colour,bool keep_far) {
                                    const InstanceData box=make_instance(x,y,z,w,h,w,colour,yaw);
                                    building_instances.push_back(box);
                                    if(keep_far) far_instances.push_back(box);
                                };
                                add_box(ground+height*0.5f,height,size,facade,height>=16.0f);
                                // Window bands, shopfront and roof plant are
                                // instances, so they cost almost no memory.
                                const float step=height>30.0f?6.0f:3.4f;
                                for(float y=5.0f;y<height-1.5f;y+=step)
                                    add_box(ground+y,1.5f,size+0.12f,{0.17f,0.21f,0.23f},false);
                                add_box(ground+1.6f,2.6f,size+0.16f,{0.15f,0.14f,0.13f},false);
                                add_box(ground+height+0.25f,0.5f,size+0.35f,{0.36f,0.34f,0.31f},false);
                                if(v2>0.45f)
                                    add_box(ground+height+1.4f,2.0f,size*0.38f,{0.50f,0.50f,0.49f},false);
                            }
                        }
                    }
                    chunk.count_all=static_cast<std::uint32_t>(building_instances.size())-
                                    chunk.first_all;
                    chunk.first_far=static_cast<std::uint32_t>(building_instances.size());
                    building_instances.insert(building_instances.end(),
                                               far_instances.begin(),far_instances.end());
                    chunk.count_far=static_cast<std::uint32_t>(far_instances.size());
                    chunk.proxy_instance=static_cast<std::uint32_t>(building_instances.size());
                    building_instances.push_back(make_instance(
                        chunk.center[0],70.0f,chunk.center[2],
                        city.spacing*5.4f,140.0f,city.spacing*5.4f,
                        {1.0f,1.0f,1.0f}));
                    city_chunks.push_back(chunk);
                }
            }
        }

        // Procedural palms: tapered, subtly curved ring-built trunks with
        // segmented bark, a crown, curved rachises and dozens of tapered leaflets.
        auto add_palm = [&](float root_x,float root_z,float scale,float phase) {
            const std::size_t palm_vertex_start = vertices.size();
            const float root_y = terrain_height(root_x,root_z);
            constexpr int trunk_sides=14;
            constexpr int trunk_steps=12;
            const float trunk_height=5.1f*scale;
            const float lean_x=0.10f*scale*std::sin(phase);
            const float lean_z=0.10f*scale*std::cos(phase);
            const auto trunk_base=static_cast<std::uint32_t>(vertices.size());
            for(int step=0;step<=trunk_steps;++step) {
                const float t=static_cast<float>(step)/trunk_steps;
                const float radius=(0.19f*(1.0f-t)+0.085f*t)*scale;
                const float cx=root_x+lean_x*t*t;
                const float cz=root_z+lean_z*t*t;
                for(int side=0;side<trunk_sides;++side) {
                    const float angle=6.28318530718f*side/trunk_sides;
                    const float rib=0.985f+0.015f*std::sin(angle*5.0f+step*0.65f);
                    const float shade=0.78f+0.12f*std::sin(angle*3.0f+step*0.9f);
                    vertices.push_back({{cx+std::cos(angle)*radius*rib,
                                         root_y+t*trunk_height,
                                         cz+std::sin(angle)*radius*rib},
                                        {0.30f*shade,0.17f*shade,0.075f*shade}});
                }
            }
            for(int step=0;step<trunk_steps;++step) {
                for(int side=0;side<trunk_sides;++side) {
                    const auto a=static_cast<std::uint32_t>(trunk_base+step*trunk_sides+side);
                    const auto b=static_cast<std::uint32_t>(trunk_base+step*trunk_sides+(side+1)%trunk_sides);
                    const auto d=static_cast<std::uint32_t>(trunk_base+(step+1)*trunk_sides+(side+1)%trunk_sides);
                    const auto e=static_cast<std::uint32_t>(trunk_base+(step+1)*trunk_sides+side);
                    indices.insert(indices.end(),{a,b,d,a,d,e});
                }
            }

            const float crown_x=root_x+lean_x;
            const float crown_y=root_y+trunk_height;
            const float crown_z=root_z+lean_z;
            // All vertices of each foliage triangle share a flutter phase,
            // keeping individual leaflets coherent instead of shearing them apart.
            const std::size_t foliage_vertex_start = vertices.size();
            constexpr int fronds=8;
            for(int frond=0;frond<fronds;++frond) {
                const float angle=phase+6.28318530718f*frond/fronds;
                const float dx=std::cos(angle), dz=std::sin(angle);
                const float length=(2.35f+0.18f*std::sin(frond*4.1f+phase))*scale;
                const float side_x=-dz, side_z=dx;
                std::array<float,3> previous{crown_x,crown_y,crown_z};
                for(int section=1;section<=12;++section) {
                    const float t=static_cast<float>(section)/12.0f;
                    const float sweep=length*t;
                    const float arch=0.62f*scale*std::sin(t*3.14159265f)-0.30f*scale*t*t;
                    const std::array<float,3> current{
                        crown_x+dx*sweep,crown_y+arch,crown_z+dz*sweep};
                    const float rachis_width=0.026f*scale*(1.0f-0.35f*t);
                    add_quad({previous[0]-side_x*rachis_width,previous[1],previous[2]-side_z*rachis_width},
                             {previous[0]+side_x*rachis_width,previous[1],previous[2]+side_z*rachis_width},
                             {current[0]+side_x*rachis_width,current[1],current[2]+side_z*rachis_width},
                             {current[0]-side_x*rachis_width,current[1],current[2]-side_z*rachis_width},
                             {0.13f,0.39f,0.12f});
                    previous=current;
                }
                // Evenly spaced, tapered paired leaflets keep each frond readable.
                for(int leaf=1;leaf<=12;++leaf) {
                    const float t=0.15f+0.065f*leaf;
                    const float sweep=length*t;
                    const float arch=0.62f*scale*std::sin(t*3.14159265f)-0.30f*scale*t*t;
                    const float blade_length=(0.35f*std::sin(t*3.14159265f)+0.045f)*scale;
                    const std::array<float,3> root{
                        crown_x+dx*sweep,crown_y+arch,crown_z+dz*sweep};
                    const float droop=(0.025f+0.065f*t)*scale;
                    for(int side_sign : {-1,1}) {
                        const float side=static_cast<float>(side_sign);
                        const std::array<float,3> tip{
                            root[0]+side_x*blade_length*side+dx*0.065f*scale,
                            root[1]-droop-0.015f*scale*std::sin(t*3.14159265f),
                            root[2]+side_z*blade_length*side+dz*0.065f*scale};
                        const std::array<float,3> edge{
                            root[0]+side_x*blade_length*side*0.52f+dx*0.032f*scale,
                            root[1]+0.012f*scale,
                            root[2]+side_z*blade_length*side*0.52f+dz*0.032f*scale};
                        const std::array<float,3> green_a{0.10f,0.34f,0.12f};
                        const std::array<float,3> green_b{0.19f,0.52f,0.16f};
                        const std::array<float,3> green_c{0.07f,0.25f,0.09f};
                        add_triangle(root,edge,tip,green_a,green_b,green_c);
                    }
                }
            }

            // Small clustered coconuts tucked beneath the crown.
            for (int nut=0; nut<3; ++nut) {
                const float nut_angle=phase+nut*2.0943951f;
                const float cx=crown_x+std::cos(nut_angle)*0.20f*scale;
                const float cy=crown_y-0.18f*scale;
                const float cz=crown_z+std::sin(nut_angle)*0.20f*scale;
                constexpr int nut_rings=6;
                constexpr int nut_sides=9;
                const auto nut_base=static_cast<std::uint32_t>(vertices.size());
                for(int ring=0;ring<=nut_rings;++ring) {
                    const float latitude=-1.5707963f+3.14159265f*ring/nut_rings;
                    for(int side=0;side<nut_sides;++side) {
                        const float longitude=6.2831853f*side/nut_sides;
                        const float radius=0.13f*scale*std::cos(latitude);
                        const float shade=0.82f+0.18f*std::sin(longitude*2.0f+nut);
                        vertices.push_back({{
                            cx+radius*std::cos(longitude),
                            cy+0.16f*scale*std::sin(latitude),
                            cz+radius*std::sin(longitude)},
                            {0.30f*shade,0.16f*shade,0.055f*shade}});
                    }
                }
                for(int ring=0;ring<nut_rings;++ring) {
                    for(int side=0;side<nut_sides;++side) {
                        const auto a=static_cast<std::uint32_t>(nut_base+ring*nut_sides+side);
                        const auto b=static_cast<std::uint32_t>(nut_base+ring*nut_sides+(side+1)%nut_sides);
                        const auto d=static_cast<std::uint32_t>(nut_base+(ring+1)*nut_sides+(side+1)%nut_sides);
                        const auto e=static_cast<std::uint32_t>(nut_base+(ring+1)*nut_sides+side);
                        indices.insert(indices.end(),{a,b,d,a,d,e});
                    }
                }
            }

            // Give every trunk, frond rachis and leaflet a shared tree sway
            // plus independent flutter metadata for each small leaf segment.
            for (std::size_t vertex_index = palm_vertex_start;
                 vertex_index < vertices.size(); ++vertex_index) {
                Vertex& vertex = vertices[vertex_index];
                const float normalized_height = std::clamp(
                    (vertex.position[1] - root_y) / trunk_height,
                    0.0f, 1.25f
                );
                const bool is_leaf =
                    vertex.color[1] > vertex.color[0] * 1.08f &&
                    vertex.color[1] > vertex.color[2] * 1.08f;
                const std::size_t foliage_triangle =
                    vertex_index >= foliage_vertex_start
                        ? (vertex_index - foliage_vertex_start) / 3u
                        : 0u;
                const float vertex_phase = is_leaf
                    ? std::sin(static_cast<float>(foliage_triangle) * 1.731f +
                               phase * 2.17f)
                    : 0.0f;
                vertex.wind[0] = std::clamp(normalized_height, 0.0f, 1.0f);
                vertex.wind[1] = phase;
                vertex.wind[2] = is_leaf ? 1.0f : 0.0f;
                vertex.wind[3] = vertex_phase;
            }
        };

        // Plant each spawn palm at the closest spot to its preferred position
        // that is clear of every carriageway and sidewalk.
        const auto plant_palm=[&](float x,float z,float scale,float phase) {
            const auto clear=[&](float px,float pz) {
                for(const auto& r:spawn_roads) {
                    const float dx=r[2]-r[0],dz=r[3]-r[1];
                    const float len2=std::max(dx*dx+dz*dz,0.0001f);
                    const float t=std::clamp(((px-r[0])*dx+(pz-r[1])*dz)/len2,0.0f,1.0f);
                    const float ex=px-r[0]-t*dx,ez=pz-r[1]-t*dz;
                    const float reach=r[4]*0.5f+4.0f;
                    if(ex*ex+ez*ez<reach*reach) return false;
                }
                return true;
            };
            for(float radius=0.0f;radius<=60.0f;radius+=1.0f) {
                for(int k=0;k<32;++k) {
                    const float angle=2.0f*pi*k/32.0f;
                    const float px=x+std::cos(angle)*radius;
                    const float pz=z+std::sin(angle)*radius;
                    if(clear(px,pz)) {
                        add_palm(px,pz,scale,phase);
                        return;
                    }
                }
            }
        };
        plant_palm(-8.0f,-5.5f,1.08f,0.2f);
        plant_palm(7.5f,-6.0f,1.00f,1.1f);
        plant_palm(-7.0f,6.0f,0.92f,2.0f);
        plant_palm(7.2f,5.8f,1.10f,2.8f);
        plant_palm(0.0f,-10.0f,0.88f,0.7f);

        // ---- Draw the elevated expressway and motorways --------------------
        const std::array<float,3> asphalt_dark{0.092f,0.090f,0.086f};
        const std::array<float,3> concrete_light{0.43f,0.42f,0.39f};
        const std::array<float,3> concrete_dark{0.30f,0.30f,0.29f};
        const std::array<float,3> paint_white{0.60f,0.60f,0.56f};
        const std::array<float,3> paint_yellow{0.62f,0.45f,0.11f};
        std::uint32_t motorway_road_id=900000u;
        for(const Deck& d:decks) {
            const std::size_t n=d.points.size();
            std::vector<std::array<float,2>> normal(n);
            for(std::size_t i=0;i<n;++i) { // shared at joints: no gaps or overlaps
                const DeckPoint& a=d.points[i==0?0:i-1];
                const DeckPoint& b=d.points[std::min(i+1,n-1)];
                const float inv=1.0f/std::max(std::hypot(b.x-a.x,b.z-a.z),0.001f);
                normal[i]={-(b.z-a.z)*inv,(b.x-a.x)*inv};
            }
            const float median=0.6f,inner=median+d.lanes*d.laneWidth,half=deck_half(d);
            float distance=0.0f,sinceSign=0.0f;
            for(std::size_t i=0;i+1<n;++i) {
                const DeckPoint &a=d.points[i],&b=d.points[i+1];
                const float length=std::max(std::hypot(b.x-a.x,b.z-a.z),0.001f);
                const auto point=[&](float f,float off,float lift) {
                    const float nx=normal[i][0]*(1-f)+normal[i+1][0]*f;
                    const float nz=normal[i][1]*(1-f)+normal[i+1][1]*f;
                    return std::array<float,3>{a.x+(b.x-a.x)*f+nx*off,a.y+(b.y-a.y)*f+lift,
                                               a.z+(b.z-a.z)*f+nz*off};
                };
                const auto strip=[&](float f0,float f1,float left,float right,float lift,
                                     const std::array<float,3>& colour) {
                    add_quad(point(f0,right,lift),point(f1,right,lift),
                             point(f1,left,lift),point(f0,left,lift),colour);
                };
                const auto wall=[&](float off,float low,float high,const std::array<float,3>& colour) {
                    add_quad(point(0,off,low),point(1,off,low),point(1,off,high),point(0,off,high),colour);
                };
                strip(0,1,-half,half,0.0f,asphalt_dark);
                if(length<70.0f) // worn wheel paths in every lane
                    for(float side:{-1.0f,1.0f}) for(int lane=0;lane<d.lanes;++lane)
                        for(float wheel:{-0.85f,0.85f}) {
                            const float off=side*(median+(lane+0.5f)*d.laneWidth)+wheel;
                            strip(0,1,off-0.32f,off+0.32f,0.025f,{0.074f,0.072f,0.069f});
                        }
                for(float side:{-1.0f,1.0f}) {
                    // Concrete median barrier and outer parapet.
                    wall(side*0.28f,0.0f,0.85f,concrete_light);
                    wall(side*half,0.0f,1.05f,concrete_light);
                    wall(side*(half-0.3f),0.0f,1.05f,concrete_light);
                    strip(0,1,std::min(side*(half-0.3f),side*half),std::max(side*(half-0.3f),side*half),1.05f,concrete_light);
                    const float yellow=side*(median+0.25f),edge=side*(inner+0.1f);
                    strip(0,1,yellow-0.09f,yellow+0.09f,0.06f,paint_yellow);
                    strip(0,1,edge-0.1f,edge+0.1f,0.06f,paint_white);
                    for(int lane=1;lane<d.lanes;++lane) {
                        const float off=side*(median+lane*d.laneWidth);
                        if(length>70.0f) { strip(0,1,off-0.07f,off+0.07f,0.06f,paint_white); continue; }
                        // 4 m dashes every 10 m, continuous across segments.
                        for(float at=std::floor(distance/16.0f)*16.0f;at<distance+length;at+=16.0f) {
                            const float f0=std::clamp((at-distance)/length,0.0f,1.0f);
                            const float f1=std::clamp((at+6.0f-distance)/length,0.0f,1.0f);
                            if(f1>f0) strip(f0,f1,off-0.07f,off+0.07f,0.06f,paint_white);
                        }
                    }
                }
                strip(0,1,-0.28f,0.28f,0.85f,concrete_light);
                if(a.lift>4.0f || b.lift>4.0f) { // box girder under the deck
                    strip(0,1,-half*0.8f,half*0.8f,-1.4f,concrete_dark);
                    for(float side:{-1.0f,1.0f}) {
                        wall(side*half,-0.55f,0.0f,concrete_light);
                        add_quad(point(0,side*half,-0.55f),point(1,side*half,-0.55f),
                                 point(1,side*half*0.8f,-1.4f),point(0,side*half*0.8f,-1.4f),concrete_dark);
                    }
                }
                for(float side:{-1.0f,1.0f}) {
                    for(int lane=0;lane<d.lanes;++lane) {
                        const float off=side*(median+(lane+0.5f)*d.laneWidth);
                        const bool forward=side<0.0f;
                        const float tx=(b.x-a.x)/length,tz=(b.z-a.z)/length;
                        RoadLaneSegment segment{};
                        segment.start=point(forward?0.0f:1.0f,off,0.07f);
                        segment.end=point(forward?1.0f:0.0f,off,0.07f);
                        segment.tangent={forward?tx:-tx,0.0f,forward?tz:-tz};
                        segment.width=d.laneWidth;
                        segment.speed_limit_mps=d.motorway?33.3f:22.2f;
                        segment.road_id=motorway_road_id;
                        segment.direction=static_cast<std::uint8_t>(forward?0:1);
                        road_lane_segments.push_back(segment);
                    }
                }
                sinceSign+=length;
                if(d.motorway && sinceSign>1500.0f) { // green overhead gantry
                    sinceSign=0.0f;
                    for(float side:{-1.0f,1.0f}) wall(side*(half-0.15f),0.0f,8.2f,concrete_dark);
                    add_quad(point(0,-half,6.4f),point(0,half,6.4f),point(0,half,6.8f),point(0,-half,6.8f),concrete_dark);
                    for(float side:{-1.0f,1.0f})
                        add_quad(point(0,side*3.0f,6.0f),point(0,side*(inner-1.0f),6.0f),
                                 point(0,side*(inner-1.0f),8.4f),point(0,side*3.0f,8.4f),{0.035f,0.25f,0.13f});
                }
                distance+=length;
            }
            ++motorway_road_id;
        }
        // Concrete piers, skipped where they would stand on a street.
        for(const Pillar& q:pillars) {
            bool onStreet=false;
            for(const auto& r:all_streets) {
                if(std::abs(q.x-r[0])>60.0f || std::abs(q.z-r[1])>60.0f) continue;
                const float dx=r[2]-r[0],dz=r[3]-r[1];
                const float t=std::clamp(((q.x-r[0])*dx+(q.z-r[1])*dz)/std::max(dx*dx+dz*dz,0.001f),0.0f,1.0f);
                if(std::hypot(q.x-r[0]-t*dx,q.z-r[1]-t*dz)<r[4]*0.5f+1.4f) { onStreet=true; break; }
            }
            if(onStreet) continue;
            const float base=surface(q.x,q.z)-1.0f,w=1.1f;
            const float x0=q.x-w,x1=q.x+w,z0=q.z-w,z1=q.z+w,top=q.top;
            add_quad({x0,base,z0},{x1,base,z0},{x1,top,z0},{x0,top,z0},concrete_light);
            add_quad({x1,base,z1},{x0,base,z1},{x0,top,z1},{x1,top,z1},concrete_light);
            add_quad({x0,base,z1},{x0,base,z0},{x0,top,z0},{x0,top,z1},concrete_light);
            add_quad({x1,base,z0},{x1,base,z1},{x1,top,z1},{x1,top,z0},concrete_light);
        }


        } else {
            // Compact standalone testing range: flat concrete pad, marked lanes,
            // cover blocks, target silhouettes and a raised movement platform.
            terrain_draws.clear();
            city_chunks.clear();
            static_world_chunks.clear();
            road_lane_segments.clear();
            const std::array<float,3> concrete{0.24f,0.26f,0.28f};
            const std::array<float,3> lane_white{0.88f,0.87f,0.78f};
            const std::array<float,3> yellow{0.95f,0.68f,0.12f};
            add_quad({-95.0f,-0.15f,-115.0f},{95.0f,-0.15f,-115.0f},
                     {95.0f,-0.15f,115.0f},{-95.0f,-0.15f,115.0f},concrete);
            // Parallel movement lanes and firing bays.
            for (int lane=0; lane<5; ++lane) {
                const float x=-48.0f+lane*24.0f;
                add_quad({x-0.12f,0.015f,-105.0f},{x+0.12f,0.015f,-105.0f},
                         {x+0.12f,0.015f,105.0f},{x-0.12f,0.015f,105.0f},lane_white);
                for (int mark=0; mark<14; ++mark) {
                    const float z=-96.0f+mark*14.0f;
                    add_quad({x-0.7f,0.02f,z},{x+0.7f,0.02f,z},
                             {x+0.7f,0.02f,z+4.0f},{x-0.7f,0.02f,z+4.0f},yellow);
                }
            }
            // Low and tall cover, arranged as a movement/peek course.
            auto block=[&](float x,float z,float w,float h,float d,
                           const std::array<float,3>& col) {
                const float x0=x-w*0.5f,x1=x+w*0.5f;
                const float z0=z-d*0.5f,z1=z+d*0.5f,y1=h;
                add_quad({x0,0,z0},{x1,0,z0},{x1,y1,z0},{x0,y1,z0},col);
                add_quad({x1,0,z1},{x0,0,z1},{x0,y1,z1},{x1,y1,z1},col);
                add_quad({x0,0,z1},{x0,0,z0},{x0,y1,z0},{x0,y1,z1},col);
                add_quad({x1,0,z0},{x1,0,z1},{x1,y1,z1},{x1,y1,z0},col);
                add_quad({x0,y1,z0},{x1,y1,z0},{x1,y1,z1},{x0,y1,z1},col);
            };
            const std::array<float,3> cover_a{0.36f,0.39f,0.42f};
            const std::array<float,3> cover_b{0.47f,0.43f,0.34f};
            for (int i=0;i<8;++i) {
                const float z=-72.0f+i*18.0f;
                block(-35.0f,z,5.0f,1.35f,4.0f,cover_a);
                block(35.0f,z+8.0f,5.0f,2.0f,4.0f,cover_b);
            }
            // Simple non-human target boards and numbered-distance markers.
            for (int i=0;i<7;++i) {
                const float x=-54.0f+i*18.0f;
                const float z=-92.0f;
                block(x,z,2.2f,2.8f,0.35f,{0.62f,0.59f,0.48f});
                add_quad({x-0.78f,1.25f,z-0.19f},{x+0.78f,1.25f,z-0.19f},
                         {x+0.78f,2.55f,z-0.19f},{x-0.78f,2.55f,z-0.19f},
                         {0.72f,0.18f,0.13f});
            }
            // Raised traversal ramp and landing platform.
            add_quad({48.0f,0.0f,38.0f},{68.0f,0.0f,38.0f},
                     {68.0f,5.0f,58.0f},{48.0f,5.0f,58.0f},
                     {0.39f,0.42f,0.45f});
            block(58.0f,68.0f,24.0f,5.0f,20.0f,{0.32f,0.35f,0.38f});

            // Visual-only explosion and fire loop. A box bounds the volume that
            // the fragment shader ray-marches. It is drawn last, without depth
            // writes, so its indices are kept apart from the world chunks.
            {
                auto effect_quad=[&](std::array<std::array<float,3>,4> corners,
                                     float material_kind,float motion_kind,float phase) {
                    const auto base=static_cast<std::uint32_t>(vertices.size());
                    for(const auto& c:corners) {
                        Vertex vertex{};
                        for(int axis=0;axis<3;++axis) vertex.position[axis]=c[axis];
                        vertex.color[0]=1.0f;vertex.color[1]=0.5f;vertex.color[2]=0.1f;
                        vertex.normal[1]=1.0f;
                        vertex.material[1]=material_kind;vertex.material[2]=1.0f;
                        vertex.wind[0]=motion_kind;vertex.wind[1]=phase;
                        vertices.push_back(vertex);
                    }
                    effect_indices.insert(effect_indices.end(),
                        {base,base+1u,base+2u,base,base+2u,base+3u});
                };
                // Ground scorch, fire glow and shockwave.
                effect_quad({{{-60,0.04f,-95},{60,0.04f,-95},{60,0.04f,25},{-60,0.04f,25}}},
                            2.9f,-4.0f,0.0f);
                // Volume bounds: keep in sync with BOX_MIN/BOX_MAX in cube.frag.
                const float x0=-40,x1=40,y0=0,y1=60,z0=-75,z1=5;
                effect_quad({{{x0,y0,z0},{x1,y0,z0},{x1,y1,z0},{x0,y1,z0}}},2.0f,-1.0f,0.0f);
                effect_quad({{{x0,y0,z1},{x1,y0,z1},{x1,y1,z1},{x0,y1,z1}}},2.0f,-1.0f,0.0f);
                effect_quad({{{x0,y0,z0},{x0,y0,z1},{x0,y1,z1},{x0,y1,z0}}},2.0f,-1.0f,0.0f);
                effect_quad({{{x1,y0,z0},{x1,y0,z1},{x1,y1,z1},{x1,y1,z0}}},2.0f,-1.0f,0.0f);
                effect_quad({{{x0,y1,z0},{x1,y1,z0},{x1,y1,z1},{x0,y1,z1}}},2.0f,-1.0f,0.0f);
                // Debris: small crosses placed by the simulation. Corners are
                // offsets; the phase carries the debris index.
                for(int piece=0;piece<ExplosionSim::MaxDebris;++piece) {
                    const float id=static_cast<float>(piece);
                    const float r=0.14f+0.08f*static_cast<float>(piece%3);
                    effect_quad({{{-r,0,0},{0,-r,0},{r,0,0},{0,r,0}}},3.2f,-3.0f,id);
                    effect_quad({{{0,0,-r},{0,-r,0},{0,0,r},{0,r,0}}},3.2f,-3.0f,id);
                }
                // Full-screen flash; drawn last so it washes over everything.
                effect_quad({{{-1,-1,0},{1,-1,0},{1,1,0},{-1,1,0}}},2.6f,-6.0f,0.0f);
            }
            camera_position={0.0f,1.72f,88.0f};
            camera_yaw=0.0f;
            camera_pitch=-0.035f;
            flight_mode=false;
        }

        // Full spherical sky shell follows the camera. A hemisphere leaves
        // its lower circular edge exposed when flying above the terrain,
        // which appears as a black ring around the horizon at high altitude.
        constexpr int sky_rings = 48;
        constexpr int sky_segments = 128;
        const auto sky_base = static_cast<std::uint32_t>(vertices.size());
        for (int ring=0; ring<=sky_rings; ++ring) {
            const float elevation = -1.57079632679f +
                (3.14159265359f * ring) / sky_rings;
            const float radial = std::cos(elevation);
            const float y = std::sin(elevation);
            for (int segment=0; segment<=sky_segments; ++segment) {
                const float angle=6.28318530718f*segment/sky_segments;
                const float horizon=1.0f-std::abs(y);
                const std::array<float,3> color{
                    0.20f+0.40f*horizon,
                    0.48f+0.30f*horizon,
                    0.88f+0.08f*horizon};
                vertices.push_back({{std::cos(angle)*radial*105.0f,
                                     y*105.0f,
                                     std::sin(angle)*radial*105.0f},
                                    {color[0],color[1],color[2]}});
            }
        }
        sky_first_index = static_cast<std::uint32_t>(indices.size());
        for(int ring=0;ring<sky_rings;++ring) {
            for(int segment=0;segment<sky_segments;++segment) {
                const auto a=static_cast<std::uint32_t>(sky_base+ring*(sky_segments+1)+segment);
                const auto b=static_cast<std::uint32_t>(a+1);
                const auto e=static_cast<std::uint32_t>(a+sky_segments+1);
                const auto d=static_cast<std::uint32_t>(e+1);
                indices.insert(indices.end(),{a,b,d,a,d,e});
            }
        }
        sky_index_count = static_cast<std::uint32_t>(indices.size())-sky_first_index;

        // Partition river, lakes, streets and palms into 500 m spatial buckets.
        // Each bucket receives a conservative sphere computed from its vertices.
        const std::uint32_t original_sky_first=sky_first_index;
        constexpr float world_chunk_size=500.0f;
        std::unordered_map<std::uint64_t,std::vector<std::uint32_t>> world_buckets;
        for(std::uint32_t index=terrain_end_index;index<original_sky_first;index+=3) {
            const std::uint32_t ia=indices[index];
            const std::uint32_t ib=indices[index+1];
            const std::uint32_t ic=indices[index+2];
            const auto& a=vertices[ia].position;
            const auto& b=vertices[ib].position;
            const auto& d=vertices[ic].position;
            const float cx=(a[0]+b[0]+d[0])/3.0f;
            const float cz=(a[2]+b[2]+d[2])/3.0f;
            const std::int32_t cell_x=static_cast<std::int32_t>(std::floor(cx/world_chunk_size));
            const std::int32_t cell_z=static_cast<std::int32_t>(std::floor(cz/world_chunk_size));
            const std::uint64_t key=(static_cast<std::uint64_t>(
                static_cast<std::uint32_t>(cell_x))<<32) |
                static_cast<std::uint32_t>(cell_z);
            auto& bucket=world_buckets[key];
            bucket.insert(bucket.end(),{ia,ib,ic});
        }
        std::vector<std::uint32_t> reordered_indices;
        reordered_indices.reserve(indices.size());
        reordered_indices.insert(reordered_indices.end(),indices.begin(),
                                 indices.begin()+terrain_end_index);
        for(const auto& entry:world_buckets) {
            const std::uint64_t key=entry.first;
            const auto& bucket=entry.second;
            const std::int32_t cell_x=static_cast<std::int32_t>(
                static_cast<std::uint32_t>(key>>32));
            const std::int32_t cell_z=static_cast<std::int32_t>(
                static_cast<std::uint32_t>(key));
            StaticWorldChunkDraw draw{};
            draw.center={(static_cast<float>(cell_x)+0.5f)*world_chunk_size,
                         55.0f,
                         (static_cast<float>(cell_z)+0.5f)*world_chunk_size};
            draw.first_index=static_cast<std::uint32_t>(reordered_indices.size());
            draw.index_count=static_cast<std::uint32_t>(bucket.size());
            float radius_squared=0.0f;
            for(std::uint32_t vertex_index:bucket) {
                const auto& p=vertices[vertex_index].position;
                const float dx=p[0]-draw.center[0];
                const float dy=p[1]-draw.center[1];
                const float dz=p[2]-draw.center[2];
                radius_squared=std::max(radius_squared,dx*dx+dy*dy+dz*dz);
            }
            draw.radius=std::sqrt(radius_squared)+4.0f;
            reordered_indices.insert(reordered_indices.end(),bucket.begin(),bucket.end());
            static_world_chunks.push_back(draw);
        }
        sky_first_index=static_cast<std::uint32_t>(reordered_indices.size());
        sky_index_count=static_cast<std::uint32_t>(indices.size())-original_sky_first;
        reordered_indices.insert(reordered_indices.end(),
            indices.begin()+original_sky_first,indices.end());
        indices.swap(reordered_indices);
        effect_first_index=static_cast<std::uint32_t>(indices.size());
        effect_index_count=static_cast<std::uint32_t>(effect_indices.size());
        indices.insert(indices.end(),effect_indices.begin(),effect_indices.end());

        // The solar disc is shaded directly on the sky dome using its real
        // angular diameter and a procedural photosphere. No nearby 3D sun
        // sphere is placed inside the atmosphere shell.

        world_index_count = static_cast<std::uint32_t>(indices.size())-world_first_index;

        building_first_index=static_cast<std::uint32_t>(indices.size());
        const std::array<float,3> cubeFront{0.88f,0.88f,0.88f};
        const std::array<float,3> cubeSide{0.76f,0.76f,0.76f};
        const std::array<float,3> cubeRoof{0.96f,0.96f,0.96f};
        add_quad({-0.5f,-0.5f,-0.5f},{0.5f,-0.5f,-0.5f},
                 {0.5f,0.5f,-0.5f},{-0.5f,0.5f,-0.5f},cubeFront);
        add_quad({0.5f,-0.5f,-0.5f},{0.5f,-0.5f,0.5f},
                 {0.5f,0.5f,0.5f},{0.5f,0.5f,-0.5f},cubeSide);
        add_quad({0.5f,-0.5f,0.5f},{-0.5f,-0.5f,0.5f},
                 {-0.5f,0.5f,0.5f},{0.5f,0.5f,0.5f},cubeFront);
        add_quad({-0.5f,-0.5f,0.5f},{-0.5f,-0.5f,-0.5f},
                 {-0.5f,0.5f,-0.5f},{-0.5f,0.5f,0.5f},cubeSide);
        add_quad({-0.5f,0.5f,-0.5f},{0.5f,0.5f,-0.5f},
                 {0.5f,0.5f,0.5f},{-0.5f,0.5f,0.5f},cubeRoof);
        add_quad({-0.5f,-0.5f,0.5f},{0.5f,-0.5f,0.5f},
                 {0.5f,-0.5f,-0.5f},{-0.5f,-0.5f,-0.5f},cubeSide);
        building_index_count=static_cast<std::uint32_t>(indices.size())-building_first_index;

        // Screen-space joystick base and thumb, rendered as a small HUD overlay.
        const std::size_t hud_vertex_start = vertices.size();
        auto add_hud_circle_raw = [&](float center_x, float center_y, float radius,
                                  const std::array<float, 3>& color,
                                  std::uint32_t& first, std::uint32_t& count) {
            first = static_cast<std::uint32_t>(indices.size());
            const auto base = static_cast<std::uint32_t>(vertices.size());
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
                indices.push_back(static_cast<std::uint32_t>(base+segment+1));
                indices.push_back(static_cast<std::uint32_t>(base+segment+2));
            }
            count = static_cast<std::uint32_t>(indices.size()) - first;
        };
        auto add_hud_circle = [&](float cx,float cy,float r,const std::array<float,3>& colour,auto&&... rest) {
            const std::size_t first=vertices.size();
            add_hud_circle_raw(cx,cy,r,colour,rest...);
            for(std::size_t i=first;i<vertices.size();++i) vertices[i].wind[0]=-7.0f;
        };
        add_hud_circle(-0.78f, -0.72f, 0.17f, {0.12f,0.19f,0.28f},
                       joystick_base_first_index, joystick_base_index_count);
        add_hud_circle(0.0f, 0.0f, 0.065f, {0.35f,0.72f,0.78f},
                       joystick_thumb_first_index, joystick_thumb_index_count);
        // Four evenly spaced flight controls in a single right-side column.
        // Keeping every circle inside the safe clip-space area avoids edge clipping
        // on narrow portrait displays.
        add_hud_circle(0.82f,  0.68f, 0.085f, {0.20f,0.62f,0.92f},
                       flight_button_first[0],flight_button_count[0]); // flight
        add_hud_circle(0.82f,  0.23f, 0.085f, {0.18f,0.78f,0.43f},
                       flight_button_first[1],flight_button_count[1]); // rise
        add_hud_circle(0.82f, -0.23f, 0.085f, {0.90f,0.40f,0.16f},
                       flight_button_first[2],flight_button_count[2]); // descend
        add_hud_circle(0.82f, -0.68f, 0.085f, {0.78f,0.68f,0.18f},
                       flight_button_first[3],flight_button_count[3]); // boost

        std::vector<std::array<float, 3>> normal_accum(vertices.size(), {0.0f, 0.0f, 0.0f});
        for (std::size_t i = 0; i + 2 < indices.size(); i += 3) {
            const std::uint32_t ia = indices[i], ib = indices[i + 1], ic = indices[i + 2];
            const auto& a = vertices[ia].position;
            const auto& b = vertices[ib].position;
            const auto& c = vertices[ic].position;
            const std::array<float, 3> ab{b[0]-a[0], b[1]-a[1], b[2]-a[2]};
            const std::array<float, 3> ac{c[0]-a[0], c[1]-a[1], c[2]-a[2]};
            const auto n = Cross3(ab, ac);
            for (std::uint32_t index : {ia, ib, ic}) {
                normal_accum[index][0] += n[0];
                normal_accum[index][1] += n[1];
                normal_accum[index][2] += n[2];
            }
        }

        for (std::size_t i = 0; i < vertices.size(); ++i) {
            const auto n = Normalize3(normal_accum[i]);
            const float x=vertices[i].position[0], y=vertices[i].position[1], z=vertices[i].position[2];
            const float r=vertices[i].color[0], g=vertices[i].color[1], b=vertices[i].color[2];
            const bool is_ocean = std::abs(y + 3.0f) < 0.002f && b > g;
            vertices[i].normal[0] = is_ocean ? 0.0f : n[0];
            vertices[i].normal[1] = is_ocean ? 1.0f : n[1];
            vertices[i].normal[2] = is_ocean ? 0.0f : n[2];
            float roughness=0.84f, metallic=0.0f, emissive=0.0f;
            const bool is_sky_vertex = b > 0.82f && r < 0.80f &&
                                       i < hud_vertex_start;
            if (is_sky_vertex || i >= hud_vertex_start) {
                emissive=1.0f; roughness=1.0f;
                if (i >= hud_vertex_start) metallic=0.2f; // never shaded as sky
            } else if (is_ocean) {
                roughness=0.16f; metallic=0.025f;
            } else if (g>r*1.08f && g>b*1.08f) {
                roughness=0.91f;
            } else if (r>g*1.12f && g>b*1.10f) {
                roughness=0.88f;
            } else {
                roughness=0.76f;
            }
            // Effect vertices (negative wind.x) keep the material kind that
            // selects their shader branch.
            if (vertices[i].wind[0] < 0.0f && vertices[i].wind[0] > -6.5f) continue;
            if (i < hud_vertex_start && r>=0.07f && r<=0.105f &&
                std::abs(r-g)<0.005f && r-b>=0.0f && r-b<0.012f) {
                roughness=0.93f; metallic=0.04f; // asphalt marker
            }
            vertices[i].material[0]=roughness;
            vertices[i].material[1]=metallic;
            vertices[i].material[2]=emissive;
        }

        // Weld duplicated triangle-list vertices into shared physical nodes.
        // This lets forces and constraints propagate across triangle seams.
        rest_vertices = vertices;
        vertex_wind_node.assign(vertices.size(), UINT32_MAX);
        std::unordered_map<std::string, std::uint32_t> node_lookup;
        node_lookup.reserve(vertices.size());
        for (std::size_t i = 0; i < vertices.size(); ++i) {
            const Vertex& vertex = vertices[i];
            if (vertex.wind[0] <= 0.001f) {
                continue;
            }

            const auto qx = static_cast<long long>(std::llround(vertex.position[0] * 10000.0f));
            const auto qy = static_cast<long long>(std::llround(vertex.position[1] * 10000.0f));
            const auto qz = static_cast<long long>(std::llround(vertex.position[2] * 10000.0f));
            const std::string key = std::to_string(qx) + ":" +
                                    std::to_string(qy) + ":" +
                                    std::to_string(qz);
            auto found = node_lookup.find(key);
            std::uint32_t node_index = 0;
            if (found == node_lookup.end()) {
                node_index = static_cast<std::uint32_t>(wind_nodes.size());
                WindNode node{};
                node.position = {vertex.position[0], vertex.position[1],
                                 vertex.position[2]};
                node.height = vertex.wind[0];
                node.tree_phase = vertex.wind[1];
                node.leaf_phase = vertex.wind[3];
                node.foliage = vertex.wind[2];
                node.anchored = vertex.wind[0] < 0.12f;
                node.inverse_mass = node.foliage > 0.5f ? 2.4f : 1.0f;
                wind_nodes.push_back(node);
                node_lookup.emplace(key, node_index);
            } else {
                node_index = found->second;
                WindNode& node = wind_nodes[node_index];
                node.height = std::max(node.height, vertex.wind[0]);
                node.foliage = std::max(node.foliage, vertex.wind[2]);
                node.inverse_mass = node.foliage > 0.5f ? 2.4f : 1.0f;
            }
            vertex_wind_node[i] = node_index;
        }

        // Every palm triangle contributes structural edge constraints.
        // Shared positions are welded above, so adjacent triangles become
        // one connected spring network instead of isolated animated pieces.
        std::unordered_set<std::uint64_t> spring_keys;
        spring_keys.reserve(indices.size());
        auto add_wind_spring = [&](std::uint32_t a, std::uint32_t b,
                                    float stiffness = 0.88f) {
            if (a == UINT32_MAX || b == UINT32_MAX || a == b) {
                return;
            }
            const std::uint32_t low = std::min(a, b);
            const std::uint32_t high = std::max(a, b);
            const std::uint64_t key =
                (static_cast<std::uint64_t>(low) << 32u) | high;
            if (!spring_keys.insert(key).second) {
                return;
            }
            const auto& pa = wind_nodes[low].position;
            const auto& pb = wind_nodes[high].position;
            const float dx = pb[0] - pa[0];
            const float dy = pb[1] - pa[1];
            const float dz = pb[2] - pa[2];
            const float length = std::sqrt(dx*dx + dy*dy + dz*dz);
            if (length > 0.0001f) {
                wind_springs.push_back({low, high, length, std::max(stiffness, 0.985f)});
            }
        };
        for (std::size_t i = world_first_index;
             i + 2 < static_cast<std::size_t>(world_first_index + world_index_count);
             i += 3) {
            const std::uint32_t a = vertex_wind_node[indices[i]];
            const std::uint32_t b = vertex_wind_node[indices[i + 1]];
            const std::uint32_t d = vertex_wind_node[indices[i + 2]];
            add_wind_spring(a, b);
            add_wind_spring(b, d);
            add_wind_spring(d, a);
        }

        // Rachis roots sit just outside the trunk's top ring. Join nearby
        // foliage roots to trunk nodes belonging to the same palm.
        for (std::uint32_t i = 0; i < wind_nodes.size(); ++i) {
            const WindNode& foliage_node = wind_nodes[i];
            if (foliage_node.foliage < 0.5f ||
                foliage_node.height < 0.92f) {
                continue;
            }
            float nearest_distance = 0.24f;
            std::uint32_t nearest = UINT32_MAX;
            for (std::uint32_t j = 0; j < wind_nodes.size(); ++j) {
                const WindNode& trunk_node = wind_nodes[j];
                if (trunk_node.foliage > 0.5f ||
                    std::abs(trunk_node.tree_phase - foliage_node.tree_phase) > 0.001f ||
                    trunk_node.height < 0.90f) {
                    continue;
                }
                const float dx = foliage_node.position[0] - trunk_node.position[0];
                const float dy = foliage_node.position[1] - trunk_node.position[1];
                const float dz = foliage_node.position[2] - trunk_node.position[2];
                const float distance = std::sqrt(dx*dx + dy*dy + dz*dz);
                if (distance < nearest_distance) {
                    nearest_distance = distance;
                    nearest = j;
                }
            }
            if (nearest != UINT32_MAX) {
                add_wind_spring(i, nearest);
            }
        }

        // Connect every disconnected piece of each palm to its physical
        // support. Triangle-list foliage and coconut meshes have duplicated
        // vertices, so edge welding alone leaves many separate components.
        // Each component is attached at its closest point to the anchored
        // trunk/canopy component of the same tree.
        {
            const std::size_t node_count = wind_nodes.size();
            std::vector<std::uint32_t> parent(node_count);
            std::vector<std::uint8_t> rank(node_count, 0);
            for (std::uint32_t i = 0; i < node_count; ++i) parent[i] = i;

            auto find_root = [&](std::uint32_t value) {
                std::uint32_t root = value;
                while (parent[root] != root) root = parent[root];
                while (parent[value] != value) {
                    const std::uint32_t next = parent[value];
                    parent[value] = root;
                    value = next;
                }
                return root;
            };
            auto unite = [&](std::uint32_t a, std::uint32_t b) {
                a = find_root(a);
                b = find_root(b);
                if (a == b) return;
                if (rank[a] < rank[b]) std::swap(a, b);
                parent[b] = a;
                if (rank[a] == rank[b]) ++rank[a];
            };

            for (const WindSpring& spring : wind_springs) {
                unite(spring.a, spring.b);
            }

            std::unordered_map<std::string, std::vector<std::uint32_t>> trees;
            for (std::uint32_t i = 0; i < node_count; ++i) {
                trees[std::to_string(wind_nodes[i].tree_phase)].push_back(i);
            }

            for (const auto& tree_entry : trees) {
                const auto& tree_nodes = tree_entry.second;
                std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> components;
                std::uint32_t anchored_component = UINT32_MAX;

                for (std::uint32_t node_index : tree_nodes) {
                    const std::uint32_t root = find_root(node_index);
                    components[root].push_back(node_index);
                    if (wind_nodes[node_index].anchored) {
                        anchored_component = root;
                    }
                }
                if (anchored_component == UINT32_MAX) continue;

                const auto support_it = components.find(anchored_component);
                if (support_it == components.end()) continue;
                const std::vector<std::uint32_t>& support = support_it->second;

                for (const auto& component_entry : components) {
                    if (component_entry.first == anchored_component) continue;
                    const auto& piece = component_entry.second;
                    float best_distance_squared = 1.0e30f;
                    std::uint32_t best_piece = UINT32_MAX;
                    std::uint32_t best_support = UINT32_MAX;

                    for (std::uint32_t piece_index : piece) {
                        const auto& p = wind_nodes[piece_index].position;
                        for (std::uint32_t support_index : support) {
                            const auto& q = wind_nodes[support_index].position;
                            const float dx = p[0] - q[0];
                            const float dy = p[1] - q[1];
                            const float dz = p[2] - q[2];
                            const float distance_squared = dx*dx + dy*dy + dz*dz;
                            if (distance_squared < best_distance_squared) {
                                best_distance_squared = distance_squared;
                                best_piece = piece_index;
                                best_support = support_index;
                            }
                        }
                    }

                    if (best_piece != UINT32_MAX && best_distance_squared < 4.0f) {
                        add_wind_spring(best_piece, best_support, 0.72f);
                        unite(best_piece, best_support);
                    }
                }
            }
        }

        wind_previous_positions.resize(wind_nodes.size());
        Logger::Info("Palm wind mesh: " +
            std::to_string(wind_nodes.size()) + " shared nodes, " +
            std::to_string(wind_springs.size()) + " structural constraints.");

        VkPhysicalDeviceMemoryProperties memory_properties{};
        vkGetPhysicalDeviceMemoryProperties(physical_device,&memory_properties);
        std::uint64_t largest_local_heap=0;
        for(std::uint32_t heap=0;heap<memory_properties.memoryHeapCount;++heap) {
            if((memory_properties.memoryHeaps[heap].flags&VK_MEMORY_HEAP_DEVICE_LOCAL_BIT)!=0)
                largest_local_heap=std::max<std::uint64_t>(largest_local_heap,
                    memory_properties.memoryHeaps[heap].size);
        }
        // Keep the world allocation below 40% of the reported device-local
        // heap, with a 416 MiB ceiling. The previous 384 MiB ceiling rejected
        // the current 390 MiB world even when the reported heap had room.
        world_memory_budget=largest_local_heap>0
            ? std::min<std::uint64_t>(416ull*1024ull*1024ull,
                std::max<std::uint64_t>(32ull*1024ull*1024ull,
                    (largest_local_heap/5ull)*2ull))
            : 160ull*1024ull*1024ull;
        if(!traffic.route.points.empty()) {
            using Vehicles::V3;
            const std::array<V3,4> paints{V3{0.45f,0.025f,0.02f},V3{0.02f,0.07f,0.22f},
                                          V3{0.62f,0.64f,0.66f},V3{0.025f,0.028f,0.03f}};
            const std::array<float,4> lengths{0.94f,1.0f,1.02f,1.08f};
            const std::array<float,4> roofs{0.0f,-0.03f,0.03f,0.14f};
            std::vector<std::uint32_t> solid,glass;
            for(int c=0;c<Vehicles::Traffic::Count;++c)
                for(const auto& m:Vehicles::BuildModel(paints[c],lengths[c],roofs[c])) {
                    Vertex v{};
                    v.position[0]=m.position.x;v.position[1]=m.position.y;v.position[2]=m.position.z;
                    v.normal[0]=m.normal.x;v.normal[1]=m.normal.y;v.normal[2]=m.normal.z;
                    v.color[0]=m.colour.x;v.color[1]=m.colour.y;v.color[2]=m.colour.z;
                    v.material[2]=-m.texture;
                    v.wind[0]=-8.0f;
                    v.wind[1]=static_cast<float>(c*Vehicles::PartCount+m.part);
                    (m.blended?glass:solid).push_back(static_cast<std::uint32_t>(vertices.size()));
                    vertices.push_back(v);
                }
            car_first_index=static_cast<std::uint32_t>(indices.size());
            car_index_count=static_cast<std::uint32_t>(solid.size());
            indices.insert(indices.end(),solid.begin(),solid.end());
            car_glass_first=static_cast<std::uint32_t>(indices.size());
            car_glass_count=static_cast<std::uint32_t>(glass.size());
            indices.insert(indices.end(),glass.begin(),glass.end());
        }
        const std::uint64_t world_bytes=
            vertices.size()*sizeof(Vertex)+indices.size()*sizeof(std::uint32_t)+
            building_instances.size()*sizeof(InstanceData);
        Logger::Info("World GPU allocation estimate: "+
            std::to_string(world_bytes/(1024ull*1024ull))+" MiB; mobile budget "+
            std::to_string(world_memory_budget/(1024ull*1024ull))+" MiB.");
        if(world_bytes>world_memory_budget) {
            Logger::Error("World geometry exceeds the mobile GPU memory budget; reduce world density or raise the device budget.");
            return false;
        }
        if (!CreateBuffer(
                vertices.size() * sizeof(Vertex), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                vertices.data(), vertex_buffer, vertex_memory, &vertex_mapped) ||
            !CreateBuffer(
                indices.size() * sizeof(std::uint32_t), VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
                indices.data(), index_buffer, index_memory) ||
            !CreateBuffer(
                building_instances.size()*sizeof(InstanceData),
                VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,building_instances.data(),
                instance_buffer,instance_memory) ||
            !CreateCommands() ||
            !CreateSynchronization()) {
            Logger::Error("Vulkan renderer resource creation failed.");
            return false;
        }
        if(!city_chunks.empty() && occlusion_queries_supported) {
            VkQueryPoolCreateInfo query_create{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
            query_create.queryType=VK_QUERY_TYPE_OCCLUSION;
            query_create.queryCount=static_cast<std::uint32_t>(city_chunks.size());
            if(vkCreateQueryPool(device,&query_create,nullptr,&city_occlusion_queries)!=VK_SUCCESS) {
                Logger::Warning("Occlusion query pool unavailable; city chunks will use frustum culling only.");
            } else {
                city_occlusion_visible.assign(city_chunks.size(),VK_TRUE);
                city_query_pending.assign(city_chunks.size(),VK_FALSE);
            }
        } else if(!city_chunks.empty()) {
            Logger::Info("Mobile fast path: occlusion queries disabled; frustum culling and distance LOD active. Set QORVEXA_OCCLUSION=1 to A/B test queries.");
        }

        initialized = true;
        Logger::Info("City 1: Solstice City — 5 sections.");
        Logger::Info("City 2: Port Aurora — 3 sections.");
        Logger::Info("City 3: Coral Bay — 3 coastal sections.");
        Logger::Info("City 4: Grand Leonida — 8 sections, the largest city.");
        Logger::Info("Districts ready: Solstice Downtown, Palmhaven, Calle Verde, Azure Coast, Ironwood, Harbor Point, Bellavista, Old Marina, Pelican Point, Seabreeze, Mariner's Row, Crown District, Northgate, Westhaven, Eastbank, Magnolia Park, Southpoint, Bayside and Cypress Grove.");
        Logger::Info("Island: 230 km across, irregular coves and headlands, pale sandy coastline.");
        Logger::Info("City infrastructure: curved roads, two-way lanes, continuous sidewalks, driveways, garages, streetlights and traffic signals.");
        Logger::Info("Qorvexa four-city, nineteen-district open world, 20 km view distance, full scene frustum culling and downtown spawn ready.");
        return true;
    }

    void SimulateWind(float frame_delta)
    {
        if (vertex_mapped == nullptr || wind_nodes.empty()) {
            return;
        }

        const float frame_time = std::clamp(frame_delta, 0.0f, 0.05f);
        if (frame_time <= 0.0f) {
            return;
        }

        constexpr float fixed_step = 1.0f / 120.0f;
        const int substeps = std::max(
            1, static_cast<int>(std::ceil(frame_time / fixed_step)));
        const float step = frame_time / static_cast<float>(substeps);
        constexpr float wind_x = 0.83f;
        constexpr float wind_z = 0.56f;

        for (int substep = 0; substep < substeps; ++substep) {
            const float simulation_time =
                elapsed_time - frame_time +
                (static_cast<float>(substep) + 1.0f) * step;

            for (std::size_t i = 0; i < wind_nodes.size(); ++i) {
                WindNode& node = wind_nodes[i];
                wind_previous_positions[i] = node.position;
                if (node.anchored) {
                    node.velocity = {0.0f, 0.0f, 0.0f};
                    continue;
                }

                const float gust =
                    1.0f +
                    0.34f * std::sin(simulation_time * 0.47f + node.tree_phase) +
                    0.19f * std::sin(simulation_time * 1.13f +
                                     node.tree_phase * 1.71f);
                const float turbulence =
                    0.13f * std::sin(simulation_time * 2.7f +
                                     node.position[0] * 1.9f +
                                     node.position[2] * 1.3f +
                                     node.leaf_phase * 2.0f);
                const float wind_speed = std::clamp(
                    4.2f * gust + turbulence, 0.8f, 8.8f);
                const float height = std::clamp(node.height, 0.0f, 1.25f);
                const float foliage = node.foliage;
                const float drag_coefficient = foliage > 0.5f ? 0.018f : 0.008f;
                const float exposed_area = foliage > 0.5f
                    ? 0.16f + height * 0.18f
                    : height * height * 0.08f;

                // Drag grows with the square of wind speed. The resulting
                // acceleration is integrated into each shared mass node.
                const float drag = 0.5f * 1.225f *
                    drag_coefficient * exposed_area *
                    wind_speed * wind_speed * 0.035f;
                const float direction_variation =
                    0.10f * std::sin(simulation_time * 0.61f +
                                     node.tree_phase * 2.1f);
                const float lateral = 0.12f * std::sin(
                    simulation_time * 0.93f + node.tree_phase +
                    node.leaf_phase);
                const float inverse_mass = node.inverse_mass;
                const float damping = foliage > 0.5f ? 1.65f : 2.8f;

                node.velocity[0] +=
                    (wind_x * (1.0f + direction_variation) * drag -
                     wind_z * lateral * drag -
                     damping * node.velocity[0]) *
                    inverse_mass * step;
                node.velocity[1] +=
                    ((foliage > 0.5f
                        ? 0.08f * std::sin(simulation_time * 1.9f +
                                           node.leaf_phase * 2.7f) * drag
                        : 0.0f) -
                     damping * node.velocity[1]) *
                    inverse_mass * step;
                node.velocity[2] +=
                    (wind_z * (1.0f + direction_variation) * drag +
                     wind_x * lateral * drag -
                     damping * node.velocity[2]) *
                    inverse_mass * step;

                node.position[0] += node.velocity[0] * step;
                node.position[1] += node.velocity[1] * step;
                node.position[2] += node.velocity[2] * step;
            }

            // Position-based spring constraints preserve the original mesh
            // edge lengths while allowing the whole connected tree to bend.
            // Several solver iterations distribute a gust from the canopy
            // down through rachises and trunk segments.
            for (int iteration = 0; iteration < 6; ++iteration) {
                for (const WindSpring& spring : wind_springs) {
                    WindNode& a = wind_nodes[spring.a];
                    WindNode& b = wind_nodes[spring.b];
                    const float dx = b.position[0] - a.position[0];
                    const float dy = b.position[1] - a.position[1];
                    const float dz = b.position[2] - a.position[2];
                    const float length = std::sqrt(
                        dx*dx + dy*dy + dz*dz);
                    if (length < 0.00001f) {
                        continue;
                    }

                    const float inverse_a = a.anchored ? 0.0f : a.inverse_mass;
                    const float inverse_b = b.anchored ? 0.0f : b.inverse_mass;
                    const float inverse_total = inverse_a + inverse_b;
                    if (inverse_total <= 0.0f) {
                        continue;
                    }

                    const float error =
                        (length - spring.rest_length) / length;
                    const float correction = error * spring.stiffness;
                    const float cx = dx * correction;
                    const float cy = dy * correction;
                    const float cz = dz * correction;

                    if (!a.anchored) {
                        const float weight = inverse_a / inverse_total;
                        a.position[0] += cx * weight;
                        a.position[1] += cy * weight;
                        a.position[2] += cz * weight;
                    }
                    if (!b.anchored) {
                        const float weight = inverse_b / inverse_total;
                        b.position[0] -= cx * weight;
                        b.position[1] -= cy * weight;
                        b.position[2] -= cz * weight;
                    }
                }
            }

            // Reconstruct velocity after constraint corrections so the next
            // substep retains the spring system's momentum and damping.
            for (std::size_t i = 0; i < wind_nodes.size(); ++i) {
                WindNode& node = wind_nodes[i];
                if (node.anchored) {
                    continue;
                }
                for (int axis = 0; axis < 3; ++axis) {
                    node.velocity[axis] =
                        (node.position[axis] -
                         wind_previous_positions[i][axis]) / step;
                }
            }
        }

        auto* output = static_cast<Vertex*>(vertex_mapped);
        for (std::size_t i = 0; i < rest_vertices.size(); ++i) {
            output[i] = rest_vertices[i];
            const std::uint32_t node_index = vertex_wind_node[i];
            if (node_index == UINT32_MAX) {
                continue;
            }
            const auto& position = wind_nodes[node_index].position;
            output[i].position[0] = position[0];
            output[i].position[1] = position[1];
            output[i].position[2] = position[2];
        }
    }

    bool Draw(float delta_time, Window& window)
    {
        if (!initialized) {
            return false;
        }

        vkWaitForFences(device, 1, &in_flight, VK_TRUE, UINT64_MAX);
        if(city_occlusion_queries!=VK_NULL_HANDLE && occlusion_has_frame) {
            for(std::size_t i=0;i<city_query_pending.size();++i) {
                if(city_query_pending[i]==VK_FALSE) continue;
                std::uint64_t samples=1;
                const VkResult query_status=vkGetQueryPoolResults(
                    device,city_occlusion_queries,static_cast<std::uint32_t>(i),1,
                    sizeof(samples),&samples,sizeof(samples),VK_QUERY_RESULT_64_BIT);
                if(query_status==VK_SUCCESS)
                    city_occlusion_visible[i]=samples>0?VK_TRUE:VK_FALSE;
                city_query_pending[i]=VK_FALSE;
            }
        }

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
        elapsed_time += dt;
        // Reserve a time range to identify the isolated test-ground scene in
        // shaders, without changing the engine's actual animation clock.
        const float shader_time = elapsed_time + (test_ground ? 100000.0f : 0.0f);
#ifdef __linux__
        if (teleport_pipe_fd >= 0) {
            char command[128]{};
            const ssize_t count = read(teleport_pipe_fd, command, sizeof(command) - 1);
            if (count > 0) {
                command[count] = '\0';
                char* value_start = command;
                while (*value_start == ' ' || *value_start == '\t') ++value_start;
                if (std::strncmp(value_start, "teleport", 8) == 0) {
                    value_start += 8;
                    while (*value_start == ' ' || *value_start == '\t') ++value_start;
                }
                char* value_end = nullptr;
                const float value = std::strtof(value_start, &value_end);
                if (value_end != value_start && std::isfinite(value)) {
                    while (*value_end == ' ' || *value_end == '\t') ++value_end;
                    float altitude_metres = value;
                    if (std::strncmp(value_end, "km", 2) == 0) altitude_metres *= 1000.0f;
                    else if (*value_end == 'm' || *value_end == '\0' || *value_end == '\n' || *value_end == '\r') {}
                    else altitude_metres = std::numeric_limits<float>::quiet_NaN();
                    if (std::isfinite(altitude_metres)) {
                        altitude_metres = std::clamp(altitude_metres, -1000.0f, 100000.0f);
                        camera_position[1] = altitude_metres + 1.72f;
                        vertical_velocity = 0.0f;
                        flight_mode = true;
                        Logger::Info("Teleported to " + std::to_string(altitude_metres / 1000.0f) + " km altitude. Flight mode enabled.");
                    } else {
                        Logger::Warning("Invalid teleport unit. Use metres or km, e.g. 4.4km.");
                    }
                } else {
                    Logger::Warning("Invalid teleport value. Example: ./tools/teleport.sh 4.4km");
                }
            }
        }
#endif
        // Palm deformation is evaluated coherently in the vertex shader.
        // The original rotating rainbow-cube test object has been removed.

        camera_yaw += window.ConsumeMouseDeltaX() * camera_config.look_sensitivity;
        const float look_y = window.ConsumeMouseDeltaY() * camera_config.look_sensitivity;
        camera_pitch += (camera_config.invert_y ? look_y : -look_y);
        constexpr float pi = 3.14159265359f;
        const float pitch_limit = std::clamp(camera_config.pitch_limit_degrees, 30.0f, 89.0f) * pi / 180.0f;
        camera_pitch = std::clamp(camera_pitch, -pitch_limit, pitch_limit);
        const bool flight_key_down = window.IsKeyDown('f');
        const bool flight_touch_pressed = window.IsTouchFlightPressed();
        if ((flight_key_down && !flight_toggle_was_down) || flight_touch_pressed) {
            flight_mode = !flight_mode;
            vertical_velocity = 0.0f;
            Logger::Info(flight_mode
                ? "Flight mode enabled. Automatic forward flight follows the camera direction."
                : "Flight mode disabled. Gravity and ground movement restored.");
        }
        flight_toggle_was_down = flight_key_down;

        const float base_speed = camera_config.movement_speed *
                                 ((window.IsKeyDown('e') || window.IsTouchBoostDown()) && flight_mode
                                      ? 5.0f : 1.0f);
        const float move_speed = base_speed * dt;
        const std::array<float, 3> horizontal_forward{
            std::sin(camera_yaw), 0.0f, -std::cos(camera_yaw)};
        const std::array<float, 3> right{
            std::cos(camera_yaw), 0.0f, std::sin(camera_yaw)};
        const std::array<float, 3> look_forward{
            std::sin(camera_yaw)*std::cos(camera_pitch),
            std::sin(camera_pitch),
            -std::cos(camera_yaw)*std::cos(camera_pitch)};
        float move_x = window.GetTouchMoveX();
        float move_y = -window.GetTouchMoveY();
        const float move_length = std::sqrt(move_x * move_x + move_y * move_y);
        if (move_length > 1.0f) {
            move_x /= move_length;
            move_y /= move_length;
        }

        if (flight_mode) {
            // Flight is camera-directed, but strictly thumbstick-driven:
            // neutral stick means zero translation. Pushing forward follows
            // the complete look vector, including camera pitch.
            camera_position[0] +=
                (look_forward[0] * move_y + right[0] * move_x) * move_speed;
            camera_position[1] += look_forward[1] * move_y * move_speed;
            camera_position[2] +=
                (look_forward[2] * move_y + right[2] * move_x) * move_speed;
            vertical_velocity = 0.0f;
        } else {
            camera_position[0] += right[0] * move_x * move_speed +
                                  horizontal_forward[0] * move_y * move_speed;
            camera_position[2] += right[2] * move_x * move_speed +
                                  horizontal_forward[2] * move_y * move_speed;
        }

        // Ground mode applies gravity and terrain collision. Flight mode
        // bypasses both, allowing free movement above the whole island.
        const float radial_distance = std::sqrt(
            camera_position[0]*camera_position[0] +
            camera_position[2]*camera_position[2]);
        constexpr float island_edge = 100000.0f;
        const bool over_island = radial_distance < island_edge;
        const float river_center_z =
            11800.0f*std::sin(camera_position[0]/14500.0f) +
            3100.0f*std::sin(camera_position[0]/3900.0f+0.7f);
        const float river_basin=17.0f*(1.0f-std::clamp(
            std::abs(camera_position[2]-river_center_z)/520.0f,0.0f,1.0f));
        const auto lake_basin=[&](float cx,float cz,float rx,float rz) {
            const float dx=(camera_position[0]-cx)/rx;
            const float dz=(camera_position[2]-cz)/rz;
            return 22.0f*(1.0f-std::clamp(std::sqrt(dx*dx+dz*dz),0.0f,1.0f));
        };
        const float basin=std::max({river_basin,
            lake_basin(-14500.0f,9000.0f,3600.0f,2600.0f),
            lake_basin(20500.0f,-13500.0f,2800.0f,3900.0f),
            lake_basin(40500.0f,17500.0f,1900.0f,1500.0f)});
        const float terrain_height = over_island
            ? 12.0f + 24.0f * std::sin(camera_position[0] * 0.000115f + 0.4f) *
                         std::cos(camera_position[2] * 0.000092f - 0.8f) +
                    11.0f * std::sin(camera_position[0] * 0.00039f +
                                     camera_position[2] * 0.00021f) *
                         std::sin(camera_position[2] * 0.00031f -
                                  camera_position[0] * 0.00017f) - basin
            : -3.0f;
        constexpr float eye_height = 1.72f;
        constexpr float gravity = 18.0f;
        const float ground_eye_height = terrain_height + eye_height;
        if (flight_mode) {
            vertical_velocity = 0.0f;
        } else if (camera_position[1] > ground_eye_height + 0.015f) {
            vertical_velocity -= gravity*dt;
            camera_position[1] += vertical_velocity*dt;
        } else {
            camera_position[1] = ground_eye_height;
            vertical_velocity = 0.0f;
        }
        if (camera_position[1] < -7.0f) {
            camera_position = {0.0f, 20.22f, 0.0f};
            camera_yaw = 0.0f;
            camera_pitch = -0.08f;
            vertical_velocity = 0.0f;
        }
        const std::array<float, 3> direction{
            std::cos(camera_pitch) * std::sin(camera_yaw),
            std::sin(camera_pitch),
            -std::cos(camera_pitch) * std::cos(camera_yaw)};
        const Mat4 view = LookAt(camera_position, direction);
        const Mat4 projection = Perspective(
            static_cast<float>(extent.width) /
            static_cast<float>(std::max(extent.height, 1u)), field_of_view);
        const Mat4 transform = Multiply(projection, view);

        VkCommandBuffer command = command_buffers[image_index];
        vkResetCommandBuffer(command, 0);

        VkCommandBufferBeginInfo begin{
            VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        if (vkBeginCommandBuffer(command, &begin) != VK_SUCCESS) {
            return false;
        }
        if(city_occlusion_queries!=VK_NULL_HANDLE)
            vkCmdResetQueryPool(command,city_occlusion_queries,0,
                static_cast<std::uint32_t>(city_chunks.size()));

        std::array<VkClearValue, 2> clear{};
        clear[0].color = {{0.035f, 0.055f, 0.09f, 1.0f}};
        clear[1].depthStencil = {0.0f, 0};

        VkRenderPassBeginInfo render{
            VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        render.renderPass = render_pass;
        render.framebuffer = framebuffers[image_index];
        render.renderArea = {{0, 0}, extent};
        render.clearValueCount = static_cast<std::uint32_t>(clear.size());
        render.pClearValues = clear.data();

        vkCmdBeginRenderPass(command, &render, VK_SUBPASS_CONTENTS_INLINE);
        vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        vkCmdBindDescriptorSets(command, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_layout,
                                0, 1, &explosion_set, 0, nullptr);
        if (test_ground) {
            explosion.Update(elapsed_time, *static_cast<ExplosionSim::Gpu*>(explosion_mapped));
        }

        if (car_index_count > 0 && !test_ground) {
            traffic.Update(dt);
            auto* matrices = static_cast<Vehicles::Matrix*>(car_mapped);
            for (int c = 0; c < Vehicles::Traffic::Count; ++c) {
                const auto& car = traffic.cars[c];
                Vehicles::Pose(car, traffic.ground(car.position.x, car.position.z),
                               matrices + c*Vehicles::PartCount);
            }
        }

        const std::array<VkBuffer,2> vertex_buffers{{vertex_buffer,instance_buffer}};
        const std::array<VkDeviceSize,2> vertex_offsets{{0,0}};
        vkCmdBindVertexBuffers(command,0,static_cast<std::uint32_t>(vertex_buffers.size()),
                               vertex_buffers.data(),vertex_offsets.data());
        vkCmdBindIndexBuffer(command, index_buffer, 0, VK_INDEX_TYPE_UINT32);
        const Mat4 grid_transform = Multiply(projection, view);
        const PushConstants grid_push{
            grid_transform,
            {camera_position[0], camera_position[1],
             camera_position[2], shader_time}
        };
        vkCmdPushConstants(
            command, pipeline_layout,
            VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
            0, sizeof(PushConstants), &grid_push);
        std::uint32_t visible_terrain_chunks=0;
        for(const TerrainDraw& chunk:terrain_draws) {
            if(!SphereVisibleInClip(grid_transform,chunk.center,chunk.radius)) {
                continue;
            }
            const float dx=chunk.center[0]-camera_position[0];
            const float dy=chunk.center[1]-camera_position[1];
            const float dz=chunk.center[2]-camera_position[2];
            const float distance_squared=dx*dx+dy*dy+dz*dz;
            // Chunks are kilometres wide, so measure to their nearest edge.
            // Measuring to the centre left coarse ground under the camera.
            const float edge=std::max(std::sqrt(distance_squared)-chunk.radius,0.0f);
            const int lod=edge<700.0f?0:edge<2000.0f?1:edge<5000.0f?2:3;
            vkCmdDrawIndexed(command,chunk.index_count[lod],1,
                             chunk.first_index[lod],0,0);
            ++visible_terrain_chunks;
        }
        // The ocean quad precedes the terrain sectors in the index buffer.
        vkCmdDrawIndexed(command,6,1,world_first_index,0,0);
        // Static river/lake/road/palm chunks are culled by the active camera frustum.
        for(const StaticWorldChunkDraw& chunk:static_world_chunks) {
            if(!SphereVisibleInClip(transform,chunk.center,chunk.radius)) continue;
            const float dx=chunk.center[0]-camera_position[0];
            const float dy=chunk.center[1]-camera_position[1];
            const float dz=chunk.center[2]-camera_position[2];
            const float chunk_limit=20000.0f+chunk.radius;
            if(dx*dx+dy*dy+dz*dz>chunk_limit*chunk_limit) continue;
            vkCmdDrawIndexed(command,chunk.index_count,1,chunk.first_index,0,0);
        }
        // The camera-following sky is intentionally always drawn.
        if(sky_index_count>0) {
            vkCmdDrawIndexed(command,sky_index_count,1,sky_first_index,0,0);
        }
        static_cast<void>(visible_terrain_chunks);
        const PushConstants world_push{
            transform,
            {camera_position[0], camera_position[1],
             camera_position[2], shader_time}
        };
        vkCmdPushConstants(
            command, pipeline_layout,
            VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
            0, sizeof(PushConstants), &world_push);
        if (car_index_count > 0) {
            vkCmdDrawIndexed(command, car_index_count, 1, car_first_index, 0, 0);
        }
        // City chunks use instanced unit-cube geometry. A previous-frame
        // occlusion result can suppress hidden chunks; an invisible bounding
        // proxy is queried every frame so newly exposed chunks return promptly.
        const PushConstants city_push{
            grid_transform,
            {camera_position[0],camera_position[1],camera_position[2],shader_time}
        };
        vkCmdPushConstants(command,pipeline_layout,
            VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,
            0,sizeof(PushConstants),&city_push);
        vkCmdBindPipeline(command,VK_PIPELINE_BIND_POINT_GRAPHICS,pipeline);
        std::uint32_t visible_city_chunks=0;
        std::uint32_t drawn_city_chunks=0;
        for(std::size_t i=0;i<city_chunks.size();++i) {
            const CityChunkDraw& chunk=city_chunks[i];
            if(!SphereVisibleInClip(grid_transform,chunk.center,chunk.radius)) continue;
            const float dx=chunk.center[0]-camera_position[0];
            const float dy=chunk.center[1]-camera_position[1];
            const float dz=chunk.center[2]-camera_position[2];
            const float distance_squared=dx*dx+dy*dy+dz*dz;
            const float city_limit=20000.0f+chunk.radius;
            if(distance_squared>city_limit*city_limit) continue;
            ++visible_city_chunks;

            bool was_occluded=false;
            if(city_occlusion_queries!=VK_NULL_HANDLE) {
                was_occluded=occlusion_has_frame && city_occlusion_visible[i]==VK_FALSE;
                vkCmdBindPipeline(command,VK_PIPELINE_BIND_POINT_GRAPHICS,occlusion_pipeline);
                vkCmdBeginQuery(command,city_occlusion_queries,
                                static_cast<std::uint32_t>(i),0);
                vkCmdDrawIndexed(command,building_index_count,1,
                    building_first_index,0,chunk.proxy_instance);
                vkCmdEndQuery(command,city_occlusion_queries,
                              static_cast<std::uint32_t>(i));
                city_query_pending[i]=VK_TRUE;
            }
            if(was_occluded) continue;

            vkCmdBindPipeline(command,VK_PIPELINE_BIND_POINT_GRAPHICS,pipeline);
            const bool use_far_lod=distance_squared>6760000.0f;
            const std::uint32_t first=use_far_lod?chunk.first_far:chunk.first_all;
            const std::uint32_t count=use_far_lod?chunk.count_far:chunk.count_all;
            if(count==0) continue;
            vkCmdDrawIndexed(command,building_index_count,count,
                             building_first_index,0,first);
            ++drawn_city_chunks;
        }
        if(city_occlusion_queries!=VK_NULL_HANDLE) occlusion_has_frame=true;
        static_cast<void>(visible_city_chunks);
        static_cast<void>(drawn_city_chunks);

        vkCmdBindPipeline(command,VK_PIPELINE_BIND_POINT_GRAPHICS,pipeline);
        // Joystick HUD is in clip space and therefore independent of the 3D camera.
        Mat4 identity{};
        identity.value[0] = identity.value[5] = identity.value[10] = identity.value[15] = 1.0f;
        if (effect_pipeline != VK_NULL_HANDLE && effect_index_count > 0) {
            vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_GRAPHICS, effect_pipeline);
            vkCmdPushConstants(command, pipeline_layout,
                VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                0, sizeof(PushConstants), &world_push);
            vkCmdDrawIndexed(command, effect_index_count, 1, effect_first_index, 0, 0);
            vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        }

        // Windows and contact shadows blend over everything behind them.
        if (effect_pipeline != VK_NULL_HANDLE && car_glass_count > 0) {
            vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_GRAPHICS, effect_pipeline);
            vkCmdPushConstants(command, pipeline_layout,
                VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                0, sizeof(PushConstants), &world_push);
            vkCmdDrawIndexed(command, car_glass_count, 1, car_glass_first, 0, 0);
            vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        }

        const PushConstants hud_push{
            identity,
            {camera_position[0], camera_position[1],
             camera_position[2], shader_time}
        };
        vkCmdPushConstants(command, pipeline_layout,
                           VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                           0, sizeof(PushConstants), &hud_push);
        vkCmdDrawIndexed(command, joystick_base_index_count, 1,
                         joystick_base_first_index, 0, 0);
        const Mat4 thumb_transform = Translation(
            -0.78f + window.GetTouchMoveX() * 0.10f,
            -0.72f - window.GetTouchMoveY() * 0.10f, 0.0f);
        const PushConstants thumb_push{
            thumb_transform,
            {camera_position[0], camera_position[1],
             camera_position[2], shader_time}
        };
        vkCmdPushConstants(command, pipeline_layout,
                           VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                           0, sizeof(PushConstants), &thumb_push);
        vkCmdDrawIndexed(command, joystick_thumb_index_count, 1,
                         joystick_thumb_first_index, 0, 0);
        for(std::size_t button=0;button<flight_button_first.size();++button) {
            const Mat4 button_transform=Translation(0.0f,0.0f,0.0f);
            const PushConstants button_push{
                button_transform,
                {camera_position[0],camera_position[1],
                 camera_position[2],shader_time}
            };
            vkCmdPushConstants(command,pipeline_layout,
                VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,
                0,sizeof(PushConstants),&button_push);
            vkCmdDrawIndexed(command,flight_button_count[button],1,
                             flight_button_first[button],0,0);
        }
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

        VkPresentInfoKHR present{};
        present.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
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
#ifdef __linux__
        texture_streamer.Stop();
        if (teleport_pipe_fd >= 0) {
            close(teleport_pipe_fd);
            teleport_pipe_fd = -1;
            unlink(teleport_pipe_path);
        }
#endif
        if (device != VK_NULL_HANDLE) {
            vkDeviceWaitIdle(device);

            if (in_flight != VK_NULL_HANDLE) vkDestroyFence(device, in_flight, nullptr);
            if (render_finished != VK_NULL_HANDLE) vkDestroySemaphore(device, render_finished, nullptr);
            if (image_available != VK_NULL_HANDLE) vkDestroySemaphore(device, image_available, nullptr);

            if (command_pool != VK_NULL_HANDLE) vkDestroyCommandPool(device, command_pool, nullptr);

            for (VkFramebuffer framebuffer : framebuffers) {
                vkDestroyFramebuffer(device, framebuffer, nullptr);
            }

            if (occlusion_pipeline != VK_NULL_HANDLE) vkDestroyPipeline(device, occlusion_pipeline, nullptr);
            if (car_buffer != VK_NULL_HANDLE) vkDestroyBuffer(device, car_buffer, nullptr);
            if (car_memory != VK_NULL_HANDLE) vkFreeMemory(device, car_memory, nullptr);
            if (explosion_pool != VK_NULL_HANDLE) vkDestroyDescriptorPool(device, explosion_pool, nullptr);
            if (explosion_set_layout != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(device, explosion_set_layout, nullptr);
            if (explosion_buffer != VK_NULL_HANDLE) vkDestroyBuffer(device, explosion_buffer, nullptr);
            if (explosion_memory != VK_NULL_HANDLE) vkFreeMemory(device, explosion_memory, nullptr);
            if (effect_pipeline != VK_NULL_HANDLE) vkDestroyPipeline(device, effect_pipeline, nullptr);
            if (pipeline != VK_NULL_HANDLE) vkDestroyPipeline(device, pipeline, nullptr);
            if (city_occlusion_queries != VK_NULL_HANDLE) vkDestroyQueryPool(device, city_occlusion_queries, nullptr);
            if (pipeline_layout != VK_NULL_HANDLE) vkDestroyPipelineLayout(device, pipeline_layout, nullptr);
            if (render_pass != VK_NULL_HANDLE) vkDestroyRenderPass(device, render_pass, nullptr);

            if (vertex_mapped != nullptr && vertex_memory != VK_NULL_HANDLE) {
                vkUnmapMemory(device, vertex_memory);
                vertex_mapped = nullptr;
            }
            if (vertex_buffer != VK_NULL_HANDLE) vkDestroyBuffer(device, vertex_buffer, nullptr);
            if (vertex_memory != VK_NULL_HANDLE) vkFreeMemory(device, vertex_memory, nullptr);
            if (index_buffer != VK_NULL_HANDLE) vkDestroyBuffer(device, index_buffer, nullptr);
            if (index_memory != VK_NULL_HANDLE) vkFreeMemory(device, index_memory, nullptr);
            if (instance_buffer != VK_NULL_HANDLE) vkDestroyBuffer(device, instance_buffer, nullptr);
            if (instance_memory != VK_NULL_HANDLE) vkFreeMemory(device, instance_memory, nullptr);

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

void VulkanRenderer::SetTestGround(bool enabled) noexcept
{
    if (impl_ && !impl_->initialized) impl_->test_ground = enabled;
}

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

const std::vector<RoadLaneSegment>& VulkanRenderer::GetRoadLaneSegments() const noexcept
{
    static const std::vector<RoadLaneSegment> empty;
    return impl_ ? impl_->road_lane_segments : empty;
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
