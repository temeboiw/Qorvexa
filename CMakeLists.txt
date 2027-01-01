cmake_minimum_required(VERSION 3.20)

project(Qorvexa
    VERSION 0.4.0
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(ANDROID)
    message(FATAL_ERROR
        "The Android native window backend is not part of Core V3 yet. "
        "Build the Linux desktop backend in Termux:X11 for this milestone.")
endif()

add_executable(Qorvexa
    game/main.cpp
    engine/core/Engine.cpp
    engine/core/Logger.cpp
    engine/core/Time.cpp
    engine/platform/Window.cpp
)

target_include_directories(Qorvexa PRIVATE
    engine
)

if(WIN32)
    target_link_libraries(Qorvexa PRIVATE user32 gdi32)
elseif(UNIX AND NOT APPLE)
    find_package(X11 REQUIRED)
    target_link_libraries(Qorvexa PRIVATE X11::X11)
endif()

if(MSVC)
    target_compile_options(Qorvexa PRIVATE /W4 /permissive-)
else()
    target_compile_options(Qorvexa PRIVATE -Wall -Wextra -Wpedantic)
endif()
