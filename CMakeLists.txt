cmake_minimum_required(VERSION 3.20)

project(Qorvexa
    VERSION 0.3.0
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_executable(Qorvexa
    game/main.cpp
    engine/core/Engine.cpp
    engine/core/Logger.cpp
    engine/core/Time.cpp
)

target_include_directories(Qorvexa PRIVATE
    engine
)

if(MSVC)
    target_compile_options(Qorvexa PRIVATE /W4 /permissive-)
else()
    target_compile_options(Qorvexa PRIVATE -Wall -Wextra -Wpedantic)
endif()
