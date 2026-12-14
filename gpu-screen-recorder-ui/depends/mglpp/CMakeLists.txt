cmake_minimum_required(VERSION 3.20)
project(mglpp LANGUAGES C CXX)

add_subdirectory(depends/mgl)

set(MGLPP_SOURCES
    src/mglpp.cpp
    src/graphics/Image.cpp
    src/graphics/Rectangle.cpp
    src/graphics/Shader.cpp
    src/graphics/Sprite.cpp
    src/graphics/Text.cpp
    src/graphics/TextEdit.cpp
    src/graphics/Texture.cpp
    src/graphics/VertexBuffer.cpp
    src/system/Clock.cpp
    src/system/MemoryMappedFile.cpp
    src/system/Utf8.cpp
    src/window/Keyboard.cpp
    src/window/Window.cpp
)

add_library(mglpp STATIC ${MGLPP_SOURCES})
set_target_properties(mglpp PROPERTIES
    CXX_STANDARD 17
)

target_include_directories(mglpp PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

target_compile_options(mglpp PRIVATE -Wall -Wextra -Wno-unused-parameter)
target_link_libraries(mglpp PUBLIC mgl)
