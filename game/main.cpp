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
    engine_config.application_name = "Qorvexa Open World";
    engine_config.version = "0.6.0";

    Qorvexa::Engine engine;
    if (!engine.Initialize(engine_config)) {
        return 1;
    }

    Qorvexa::WindowConfig window_config;
    window_config.title = "Qorvexa Open World - Vulkan";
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

    Qorvexa::CameraConfig camera_config;
    camera_config.field_of_view_degrees = 75.0f;
    camera_config.movement_speed = 5.0f;
    camera_config.look_sensitivity = 0.0025f;
    camera_config.pitch_limit_degrees = 85.0f;
    camera_config.invert_y = false;
    renderer.SetCameraConfig(camera_config);
    Qorvexa::Logger::Info("Qorvexa open world started at the downtown city plaza.");
    Qorvexa::Logger::Info("Render distance: 20 km. Terrain, streets, props and city chunks use camera-frustum culling.");
    Qorvexa::Logger::Info("Touch: drag the visible left joystick to move; drag right half to look.");
    Qorvexa::Logger::Info("Keyboard: WASD move and mouse look.");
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
