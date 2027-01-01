#include "core/Engine.hpp"
#include "core/Logger.hpp"

int main()
{
    Qorvexa::EngineConfig config;
    config.application_name = "Qorvexa Core Test";
    config.version = "0.1.0";

    Qorvexa::Engine engine;

    if (!engine.Initialize(config)) {
        return 1;
    }

    Qorvexa::Logger::Info("Hello from Qorvexa Core V1.");

    if (!engine.Tick()) {
        engine.Shutdown();
        return 1;
    }

    Qorvexa::Logger::Info(
        "Frame " + std::to_string(engine.GetFrameCount()) +
        " processed."
    );

    engine.Shutdown();

    return 0;
}
