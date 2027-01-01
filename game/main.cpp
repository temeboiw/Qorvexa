#include "core/Engine.hpp"
#include "core/Logger.hpp"

#include <cctype>
#include <iostream>

#ifdef _WIN32
#include <conio.h>
#else
#include <sys/select.h>
#include <termios.h>
#include <unistd.h>
#endif

namespace {

class ConsoleInput final {
public:
    ConsoleInput()
    {
#ifndef _WIN32
        if (::isatty(STDIN_FILENO) && ::tcgetattr(STDIN_FILENO, &original_) == 0) {
            termios raw = original_;
            raw.c_lflag &= static_cast<tcflag_t>(~(ICANON | ECHO));
            raw.c_cc[VMIN] = 0;
            raw.c_cc[VTIME] = 0;

            if (::tcsetattr(STDIN_FILENO, TCSANOW, &raw) == 0) {
                terminal_configured_ = true;
            }
        }
#endif
    }

    ~ConsoleInput()
    {
#ifndef _WIN32
        if (terminal_configured_) {
            ::tcsetattr(STDIN_FILENO, TCSANOW, &original_);
            std::cout << '\n';
        }
#endif
    }

    bool IsQuitRequested() const
    {
#ifdef _WIN32
        if (_kbhit() == 0) {
            return false;
        }
        const int key = _getch();
        return std::tolower(static_cast<unsigned char>(key)) == 'q';
#else
        if (!terminal_configured_) {
            return false;
        }

        fd_set read_set;
        FD_ZERO(&read_set);
        FD_SET(STDIN_FILENO, &read_set);

        timeval timeout{};
        const int ready = ::select(STDIN_FILENO + 1, &read_set, nullptr, nullptr, &timeout);
        if (ready <= 0 || !FD_ISSET(STDIN_FILENO, &read_set)) {
            return false;
        }

        char key = 0;
        if (::read(STDIN_FILENO, &key, 1) != 1) {
            return false;
        }

        return std::tolower(static_cast<unsigned char>(key)) == 'q';
#endif
    }

private:
#ifndef _WIN32
    termios original_{};
    bool terminal_configured_ = false;
#endif
};

}

int main()
{
    Qorvexa::EngineConfig config;
    config.application_name = "Qorvexa Core — Unlimited FPS Test";
    config.version = "0.3.0";

    Qorvexa::Engine engine;

    if (!engine.Initialize(config)) {
        return 1;
    }

    ConsoleInput input;

    Qorvexa::Logger::Info("Unlimited FPS test started. Frame pacing is disabled.");
    Qorvexa::Logger::Info("Press Q to shut down Qorvexa.");

    while (engine.GetState() == Qorvexa::EngineState::Running) {
        if (input.IsQuitRequested()) {
            Qorvexa::Logger::Info("Shutdown requested from keyboard.");
            break;
        }

        if (!engine.Tick()) {
            Qorvexa::Logger::Error("Engine tick failed.");
            engine.Shutdown();
            return 1;
        }
    }

    engine.Shutdown();
    return 0;
}
