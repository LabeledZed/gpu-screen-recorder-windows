cmake_minimum_required(VERSION 3.20)
project(mgl LANGUAGES C CXX)

set(MGL_SOURCES
    src/graphics/glyph_map.c
    src/graphics/image.c
    src/graphics/primitive_type.c
    src/graphics/quad_batch.c
    src/graphics/rectangle.c
    src/graphics/shader.c
    src/graphics/sprite.c
    src/graphics/texture.c
    src/graphics/vertex.c
    src/graphics/vertex_buffer.c
    src/graphics/backend/graphics.c
    src/system/clock.c
    src/system/fileutils.c
    src/system/utf8.c
    src/window/window.c
)

if(WIN32)
    list(APPEND MGL_SOURCES
        src/gl_win32.c
        src/mgl_win32.c
        src/graphics/backend/wgl.c
        src/graphics/text_win32.cpp
        src/graphics/text_edit_win32.cpp
        src/window/key_win32.c
        src/window/win32.c
    )
endif()

add_library(mgl STATIC ${MGL_SOURCES})
set_target_properties(mgl PROPERTIES
    C_STANDARD 11
    CXX_STANDARD 17
)

target_include_directories(mgl PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

target_compile_options(mgl PRIVATE -Wall -Wextra -Wno-unused-parameter)

if(WIN32)
    target_link_libraries(mgl PUBLIC
        opengl32
        gdi32
        user32
        dwmapi
        dwrite
        ws2_32
        m
    )
endif()
