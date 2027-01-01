#pragma once

#include <cstdint>
#include <string>

namespace Qorvexa {

struct WindowConfig {
    std::string title = "Qorvexa Engine";
    std::uint32_t width = 1280;
    std::uint32_t height = 720;
};

class Window final {
public:
    Window() = default;
    ~Window();

    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

    bool Create(const WindowConfig& config = {});
    void PollEvents();
    void Present();
    void Destroy();
    void SetMouseCapture(bool captured);
    [[nodiscard]] bool IsKeyDown(char key) const noexcept;
    [[nodiscard]] float ConsumeMouseDeltaX() noexcept;
    [[nodiscard]] float ConsumeMouseDeltaY() noexcept;
    [[nodiscard]] float GetTouchMoveX() const noexcept;
    [[nodiscard]] float GetTouchMoveY() const noexcept;
    [[nodiscard]] bool IsTouchRiseDown() const noexcept;
    [[nodiscard]] bool IsTouchDescendDown() const noexcept;
    [[nodiscard]] bool IsTouchBoostDown() const noexcept;
    [[nodiscard]] bool IsTouchFlightPressed() const noexcept;

    [[nodiscard]] bool IsOpen() const noexcept;
    [[nodiscard]] std::uint32_t GetWidth() const noexcept;
    [[nodiscard]] std::uint32_t GetHeight() const noexcept;
    [[nodiscard]] void* GetNativeDisplay() const noexcept;
    [[nodiscard]] std::uintptr_t GetNativeHandle() const noexcept;

private:
    bool open_ = false;
    std::uint32_t width_ = 0;
    std::uint32_t height_ = 0;
    std::string title_;

#ifdef _WIN32
    void* window_handle_ = nullptr;
    void* instance_handle_ = nullptr;
#elif defined(__linux__)
    struct LinuxData;
    LinuxData* linux_ = nullptr;
#endif
};

}
