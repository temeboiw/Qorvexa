cmake_minimum_required(VERSION 3.20)

project(Qorvexa
    VERSION 0.6.0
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
    engine/platform/Window.cpp
)

target_include_directories(Qorvexa PRIVATE engine)

if(WIN32)
    target_link_libraries(Qorvexa PRIVATE user32 gdi32)
elseif(UNIX AND NOT APPLE)
    find_package(X11 REQUIRED)
    find_package(Vulkan REQUIRED)
    find_program(QORVEXA_GLSLC glslc)

    if(NOT QORVEXA_GLSLC)
        message(FATAL_ERROR "glslc is required. Install the glslc package.")
    endif()

    set(QORVEXA_SHADER_OUTPUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/shaders")
    file(MAKE_DIRECTORY "${QORVEXA_SHADER_OUTPUT_DIR}")

    add_custom_command(
        OUTPUT "${QORVEXA_SHADER_OUTPUT_DIR}/cube.vert.spv"
        COMMAND "${QORVEXA_GLSLC}"
            -O
            "${CMAKE_CURRENT_SOURCE_DIR}/assets/shaders/cube.vert"
            -o "${QORVEXA_SHADER_OUTPUT_DIR}/cube.vert.spv"
        DEPENDS assets/shaders/cube.vert
        VERBATIM
    )

    add_custom_command(
        OUTPUT "${QORVEXA_SHADER_OUTPUT_DIR}/cube.frag.spv"
        COMMAND "${QORVEXA_GLSLC}"
            -O
            "${CMAKE_CURRENT_SOURCE_DIR}/assets/shaders/cube.frag"
            -o "${QORVEXA_SHADER_OUTPUT_DIR}/cube.frag.spv"
        DEPENDS assets/shaders/cube.frag
        VERBATIM
    )

    add_custom_target(QorvexaShaders DEPENDS
        "${QORVEXA_SHADER_OUTPUT_DIR}/cube.vert.spv"
        "${QORVEXA_SHADER_OUTPUT_DIR}/cube.frag.spv"
    )

    target_sources(Qorvexa PRIVATE
        engine/graphics/vulkan/VulkanRenderer.cpp
        engine/graphics/vulkan/TextureStreamer.cpp
    )
    add_dependencies(Qorvexa QorvexaShaders)

    target_link_libraries(Qorvexa PRIVATE
        X11::X11
        Vulkan::Vulkan
    )

    target_compile_definitions(Qorvexa PRIVATE
        QORVEXA_VERTEX_SHADER_PATH="${QORVEXA_SHADER_OUTPUT_DIR}/cube.vert.spv"
        QORVEXA_FRAGMENT_SHADER_PATH="${QORVEXA_SHADER_OUTPUT_DIR}/cube.frag.spv"
    )
endif()

if(MSVC)
    target_compile_options(Qorvexa PRIVATE /W4 /permissive-)
    target_compile_options(Qorvexa PRIVATE $<$<CONFIG:Release>:/O2>)
else()
    target_compile_options(Qorvexa PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(Qorvexa PRIVATE $<$<CONFIG:Release>:-O3>)
endif()
