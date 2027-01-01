#pragma once

#include <chrono>
#include <cstdint>
#include <string>

namespace Qorvexa {

enum class EngineState {
    Uninitialized,
    Running,
    Stopped,
    Failed
};

struct EngineConfig {
    std::string application_name = "Qorvexa Application";
    std::string version = "0.1.0";
};

class Engine final {
public:
    Engine() = default;
    ~Engine();

    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    bool Initialize(const EngineConfig& config = {});
    bool Tick();
    void Shutdown();

    [[nodiscard]] EngineState GetState() const noexcept;
    [[nodiscard]] const EngineConfig& GetConfig() const noexcept;
    [[nodiscard]] std::uint64_t GetFrameCount() const noexcept;
    [[nodiscard]] float GetDeltaTime() const noexcept;

private:
    EngineConfig config_{};
    EngineState state_ = EngineState::Uninitialized;

    std::chrono::steady_clock::time_point last_frame_time_{};
    std::uint64_t frame_count_ = 0;
    float delta_time_ = 0.0f;
};

}
