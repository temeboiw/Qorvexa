#include "core/Engine.hpp"

#include "core/Logger.hpp"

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
    time_.Reset();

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

    time_.Update();
    return true;
}

void Engine::Shutdown()
{
    if (state_ == EngineState::Stopped ||
        state_ == EngineState::Uninitialized) {
        return;
    }

    Logger::Info("Engine shutting down.");
    Logger::Info("Frames processed: " + std::to_string(GetFrameCount()));

    const double runtime = GetTotalTime();
    Logger::Info("Runtime: " + std::to_string(runtime) + " seconds");

    if (runtime > 0.0) {
        const double average_fps =
            static_cast<double>(GetFrameCount()) / runtime;
        Logger::Info("Average FPS: " + std::to_string(average_fps));
    }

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
    return time_.GetFrameCount();
}

float Engine::GetDeltaTime() const noexcept
{
    return time_.GetDeltaTime();
}

double Engine::GetTotalTime() const noexcept
{
    return time_.GetTotalTime();
}

float Engine::GetFramesPerSecond() const noexcept
{
    return time_.GetFramesPerSecond();
}

}
