#pragma once

#include "core/Time.hpp"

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
    std::string version = "0.3.0";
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
    [[nodiscard]] double GetTotalTime() const noexcept;
    [[nodiscard]] float GetFramesPerSecond() const noexcept;

private:
    EngineConfig config_{};
    EngineState state_ = EngineState::Uninitialized;
    Time time_{};
};

}
