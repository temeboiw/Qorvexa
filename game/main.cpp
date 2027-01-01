#include "core/Engine.hpp"
#include "core/Logger.hpp"
#include "platform/Window.hpp"

int main()
{
    Qorvexa::EngineConfig engine_config;
    engine_config.application_name = "Qorvexa Native Window Test";
    engine_config.version = "0.4.0";

    Qorvexa::Engine engine;
    if (!engine.Initialize(engine_config)) {
        return 1;
    }

    Qorvexa::WindowConfig window_config;
    window_config.title = "Qorvexa Engine v0.4.0";
    window_config.width = 1280;
    window_config.height = 720;

    Qorvexa::Window window;
    if (!window.Create(window_config)) {
        Qorvexa::Logger::Error("Window initialization failed.");
        engine.Shutdown();
        return 1;
    }

    Qorvexa::Logger::Info("Native window test started.");
    Qorvexa::Logger::Info("Close the window or press Q / Escape to shut down.");

    while (engine.GetState() == Qorvexa::EngineState::Running &&
           window.IsOpen()) {
        window.PollEvents();

        if (!window.IsOpen()) {
            break;
        }

        if (!engine.Tick()) {
            Qorvexa::Logger::Error("Engine tick failed.");
            break;
        }

        window.Present();
    }

    window.Destroy();
    engine.Shutdown();
    return 0;
}
