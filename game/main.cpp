#include "core/Engine.hpp"
#include "core/Logger.hpp"
#include "platform/Window.hpp"

#include <chrono>
#include <thread>

#ifdef __linux__
#include "graphics/vulkan/VulkanRenderer.hpp"
#endif

int main()
{
    constexpr auto target_frame_time = std::chrono::duration<double>(1.0 / 60.0);

    Qorvexa::EngineConfig engine_config;
    engine_config.application_name = "Qorvexa Vulkan Graphics Test";
    engine_config.version = "0.5.0";

    Qorvexa::Engine engine;
    if (!engine.Initialize(engine_config)) {
        return 1;
    }

    Qorvexa::WindowConfig window_config;
    window_config.title = "Qorvexa Engine v0.5.0 - Vulkan";
    window_config.width = 1280;
    window_config.height = 720;

    Qorvexa::Window window;
    if (!window.Create(window_config)) {
        Qorvexa::Logger::Error("Window initialization failed.");
        engine.Shutdown();
        return 1;
    }

#ifdef __linux__
    Qorvexa::VulkanRenderer renderer;
    if (!renderer.Initialize(window)) {
        Qorvexa::Logger::Error("Vulkan initialization failed.");
        renderer.Shutdown();
        window.Destroy();
        engine.Shutdown();
        return 1;
    }

    renderer.SetFieldOfView(75.0f);
    Qorvexa::Logger::Info("3D camera and grid platform demo started.");
    Qorvexa::Logger::Info("Touch: drag left half to move, drag right half to look.");
    Qorvexa::Logger::Info("Keyboard: WASD move, mouse look, Space up, X down.");
    Qorvexa::Logger::Info("Camera FOV: 75 degrees (configurable in game/main.cpp).");
    Qorvexa::Logger::Info("Frame rate limit: 60 FPS. Press Q / Escape to quit.");

    while (engine.GetState() == Qorvexa::EngineState::Running &&
           window.IsOpen()) {
        const auto frame_start = std::chrono::steady_clock::now();

        window.PollEvents();
        if (!window.IsOpen()) {
            break;
        }

        if (!engine.Tick()) {
            Qorvexa::Logger::Error("Engine tick failed.");
            break;
        }

        if (!renderer.DrawFrame(engine.GetDeltaTime())) {
            Qorvexa::Logger::Error("Vulkan frame rendering stopped.");
            break;
        }

        std::this_thread::sleep_until(frame_start + target_frame_time);
    }

    renderer.Shutdown();
#else
    Qorvexa::Logger::Info("Native window test started.");
    Qorvexa::Logger::Info("Frame rate limit: 60 FPS.");
    Qorvexa::Logger::Info("Close the window or press Q / Escape to shut down.");

    while (engine.GetState() == Qorvexa::EngineState::Running &&
           window.IsOpen()) {
        const auto frame_start = std::chrono::steady_clock::now();

        window.PollEvents();
        if (!window.IsOpen()) {
            break;
        }
        if (!engine.Tick()) {
            Qorvexa::Logger::Error("Engine tick failed.");
            break;
        }
        window.Present();

        std::this_thread::sleep_until(frame_start + target_frame_time);
    }
#endif

    window.Destroy();
    engine.Shutdown();
    return 0;
}
