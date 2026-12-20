cmake_minimum_required(VERSION 3.20)
project(gpu-screen-recorder C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

set(FFMPEG_INCLUDE_DIR "${CMAKE_SOURCE_DIR}/third_party/ffmpeg/include" CACHE PATH "FFmpeg include directory")
set(FFMPEG_LIB_DIR "${CMAKE_SOURCE_DIR}/third_party/ffmpeg/lib" CACHE PATH "FFmpeg import lib directory")

set(GSR_COMMON_SOURCES
    src/capture/capture.c
    src/encoder/encoder.c
    src/encoder/video/video.c
    src/encoder/video/software.c
    src/window/window.c
    src/replay_buffer/replay_buffer.c
    src/replay_buffer/replay_buffer_ram.c
    src/replay_buffer/replay_buffer_disk.c
    src/log.c
    src/json.c
    src/ffmpeg_utils.c
    src/recorder/audio_codec.c
    src/recorder/video_codec.c
    src/recorder/codec_select.c
    src/recorder/windowing.c
    src/recorder/capture_source.c
    src/recorder/capture_setup.c
    src/recorder/audio_input.c
    src/recorder/audio_capture.c
    src/recorder/audio_resampler.c
    src/recorder/recording_clock.c
    src/recorder/muxer.c
    src/recorder/replay_save.c
    src/recorder/screenshot.c
    src/recorder/recorder.c
    src/cli/commands.c
    src/shader.c
    src/color_conversion.c
    src/library_loader.c
    src/image_writer.c
    src/args_parser.c
    src/defs.c
    src/plugins.c
    src/cli/main.c
)

if(WIN32)
    list(APPEND GSR_COMMON_SOURCES
        src/window/win32.c
        src/egl_win32.c
        src/capture/dxgi.c
        src/capture/win32_window.c
        src/capture/win32_camera.c
        src/codec_query/d3d11.c
        src/encoder/video/d3d11.c
        src/sound_win32.c
        src/cli/ipc_win32.c
        src/utils_win32.c
    )
endif()

add_executable(gpu-screen-recorder ${GSR_COMMON_SOURCES})

target_include_directories(gpu-screen-recorder PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/external"
    "${FFMPEG_INCLUDE_DIR}"
)

target_compile_definitions(gpu-screen-recorder PRIVATE
    GSR_VERSION="6.2.3b"
    GSR_APP_AUDIO=1
    _CRT_SECURE_NO_WARNINGS
)

target_compile_options(gpu-screen-recorder PRIVATE -Wall -Wextra -Wno-unused-parameter)

target_link_directories(gpu-screen-recorder PRIVATE "${FFMPEG_LIB_DIR}")

target_link_libraries(gpu-screen-recorder PRIVATE
    avcodec
    avformat
    avutil
    avfilter
    swresample
    swscale
    -static-libgcc
    -Wl,-Bstatic
    pthread
    -Wl,-Bdynamic
    m
    d3d11
    dxgi
    opengl32
    gdi32
    user32
    dwmapi
    shell32
    ole32
    uuid
    ws2_32
    bcrypt
    psapi
    ksuser
    mmdevapi
    mf
    mfplat
    mfreadwrite
    mfuuid
)

add_executable(gsr-cli
    tools/gsr-cli/main.c
    src/json.c
    src/log.c
)

target_include_directories(gsr-cli PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/external"
)

target_compile_definitions(gsr-cli PRIVATE
    GSR_VERSION="6.2.3b"
    _CRT_SECURE_NO_WARNINGS
)

if(WIN32)
    target_link_libraries(gsr-cli PRIVATE -static-libgcc ws2_32 shell32)
endif()
