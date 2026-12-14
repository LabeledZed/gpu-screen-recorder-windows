cmake_minimum_required(VERSION 3.20)
project(gsr-notify LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(GSR_STATIC_CPP_RUNTIME
    -static-libgcc
    -static-libstdc++
    -Wl,-Bstatic,--whole-archive
    winpthread
    -Wl,--no-whole-archive,-Bdynamic
)

add_executable(gsr-notify WIN32
    src/RectangleRenderer.cpp
    src/main_win32.cpp
)

target_include_directories(gsr-notify PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_SOURCE_DIR}/gpu-screen-recorder-ui/include"
)

target_compile_definitions(gsr-notify PRIVATE
    GSR_NOTIFY_RESOURCES_PATH="gsr-notify"
    _CRT_SECURE_NO_WARNINGS
    NOMINMAX
)

target_compile_options(gsr-notify PRIVATE -Wall -Wextra -Wno-unused-parameter)

target_link_libraries(gsr-notify PRIVATE
    mglpp
    ${GSR_STATIC_CPP_RUNTIME}
    opengl32
    dwmapi
    winmm
    shell32
    user32
    gdi32
)

add_custom_target(gsr-notify-resources ALL
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/images" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/gsr-notify/images"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/shaders" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/gsr-notify/shaders"
    COMMENT "Copying gsr-notify runtime resources (images, shaders)"
)
add_dependencies(gsr-notify gsr-notify-resources)
