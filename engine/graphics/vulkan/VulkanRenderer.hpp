#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace Qorvexa {

class Window;

struct CameraConfig {
    float field_of_view_degrees = 75.0f;
    float movement_speed = 5.0f;
    float look_sensitivity = 0.0025f;
    float pitch_limit_degrees = 85.0f;
    bool invert_y = false;
};

struct RoadLaneSegment {
    std::array<float,3> start{};
    std::array<float,3> end{};
    std::array<float,3> tangent{};
    float width = 3.25f;
    float speed_limit_mps = 13.9f;
    std::uint32_t road_id = 0;
    std::uint8_t direction = 0;
};

class VulkanRenderer final {
public:
    VulkanRenderer();
    ~VulkanRenderer();

    VulkanRenderer(const VulkanRenderer&) = delete;
    VulkanRenderer& operator=(const VulkanRenderer&) = delete;

    void SetTestGround(bool enabled) noexcept;
    bool Initialize(Window& window);
    bool DrawFrame(float delta_time);
    void SetFieldOfView(float degrees) noexcept;
    [[nodiscard]] float GetFieldOfView() const noexcept;
    [[nodiscard]] const std::vector<RoadLaneSegment>& GetRoadLaneSegments() const noexcept;
    void SetCameraConfig(const CameraConfig& config) noexcept;
    [[nodiscard]] CameraConfig GetCameraConfig() const noexcept;
    void Shutdown();

    [[nodiscard]] bool IsInitialized() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}
