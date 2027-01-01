#pragma once

#include <memory>

namespace Qorvexa {

class Window;

struct CameraConfig {
    float field_of_view_degrees = 75.0f;
    float movement_speed = 5.0f;
    float look_sensitivity = 0.0025f;
    float pitch_limit_degrees = 85.0f;
    bool invert_y = false;
};

class VulkanRenderer final {
public:
    VulkanRenderer();
    ~VulkanRenderer();

    VulkanRenderer(const VulkanRenderer&) = delete;
    VulkanRenderer& operator=(const VulkanRenderer&) = delete;

    bool Initialize(Window& window);
    bool DrawFrame(float delta_time);
    void SetFieldOfView(float degrees) noexcept;
    [[nodiscard]] float GetFieldOfView() const noexcept;
    void SetCameraConfig(const CameraConfig& config) noexcept;
    [[nodiscard]] CameraConfig GetCameraConfig() const noexcept;
    void Shutdown();

    [[nodiscard]] bool IsInitialized() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}
