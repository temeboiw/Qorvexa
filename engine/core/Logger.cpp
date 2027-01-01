#include "core/Logger.hpp"

#include <iostream>

namespace Qorvexa {

void Logger::Write(LogLevel level, std::string_view message)
{
    std::ostream& output =
        (level == LogLevel::Error) ? std::cerr : std::cout;

    switch (level) {
        case LogLevel::Info:
            output << "[INFO] ";
            break;

        case LogLevel::Warning:
            output << "[WARNING] ";
            break;

        case LogLevel::Error:
            output << "[ERROR] ";
            break;
    }

    output << message << '\n';
}

void Logger::Info(std::string_view message)
{
    Write(LogLevel::Info, message);
}

void Logger::Warning(std::string_view message)
{
    Write(LogLevel::Warning, message);
}

void Logger::Error(std::string_view message)
{
    Write(LogLevel::Error, message);
}

}
