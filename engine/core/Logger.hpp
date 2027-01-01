#pragma once

#include <string_view>

namespace Qorvexa {

enum class LogLevel {
    Info,
    Warning,
    Error
};

class Logger final {
public:
    static void Write(LogLevel level, std::string_view message);

    static void Info(std::string_view message);
    static void Warning(std::string_view message);
    static void Error(std::string_view message);
};

}
