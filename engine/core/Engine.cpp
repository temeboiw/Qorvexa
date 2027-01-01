#include "core/Engine.hpp"

#include "core/Logger.hpp"

#include <utility>

namespace Qorvexa {

Engine::~Engine()
{
    Shutdown();
}

bool Engine::Initialize(const EngineConfig& config)
{
    if (state_ != EngineState::Uninitialized) {
        Logger::Error("Engine initialization requested in an invalid state.");
        return false;
    }

    if (config.application_name.empty()) {
        Logger::Error("Application name cannot be empty.");
        state_ = EngineState::Failed;
        return false;
    }

    config_ = config;
    frame_count_ = 0;
    delta_time_ = 0.0f;
    last_frame_time_ = std::chrono::steady_clock::now();

    state_ = EngineState::Running;

    Logger::Info("Qorvexa Engine v" + config_.version);
    Logger::Info("Application: " + config_.application_name);
    Logger::Info("Engine initialized.");

    return true;
}

bool Engine::Tick()
{
    if (state_ != EngineState::Running) {
        Logger::Warning("Cannot process a frame: engine is not running.");
        return false;
    }

    const auto current_time = std::chrono::steady_clock::now();
    const std::chrono::duration<float> elapsed =
        current_time - last_frame_time_;

    delta_time_ = elapsed.count();
    last_frame_time_ = current_time;

    ++frame_count_;

    return true;
}

void Engine::Shutdown()
{
    if (state_ == EngineState::Stopped ||
        state_ == EngineState::Uninitialized) {
        return;
    }

    Logger::Info("Engine shutting down.");
    Logger::Info("Frames processed: " + std::to_string(frame_count_));

    state_ = EngineState::Stopped;
}

EngineState Engine::GetState() const noexcept
{
    return state_;
}

const EngineConfig& Engine::GetConfig() const noexcept
{
    return config_;
}

std::uint64_t Engine::GetFrameCount() const noexcept
{
    return frame_count_;
}

float Engine::GetDeltaTime() const noexcept
{
    return delta_time_;
}

}
