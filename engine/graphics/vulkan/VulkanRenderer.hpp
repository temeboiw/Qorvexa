#pragma once

#include <memory>

namespace Qorvexa {

class Window;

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
    void Shutdown();

    [[nodiscard]] bool IsInitialized() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}
