cmake_minimum_required(VERSION 3.20)
project(GPUScreenRecorderWindows LANGUAGES C CXX)

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

set(FFMPEG_INCLUDE_DIR "${CMAKE_SOURCE_DIR}/third_party/ffmpeg/include")
set(FFMPEG_LIB_DIR "${CMAKE_SOURCE_DIR}/third_party/ffmpeg/lib")

add_subdirectory(gpu-screen-recorder)
add_subdirectory(gpu-screen-recorder-ui)
add_subdirectory(gpu-screen-recorder-notification)

# Copy the custom FFmpeg 9.0 DLLs from the workspace root into build/bin so executables run directly
set(GSR_FFMPEG_DLLS
    avcodec-63.dll
    avfilter-12.dll
    avformat-63.dll
    avutil-61.dll
    swresample-7.dll
    swscale-10.dll
)

foreach(dll ${GSR_FFMPEG_DLLS})
    if(EXISTS "${CMAKE_SOURCE_DIR}/${dll}")
        configure_file("${CMAKE_SOURCE_DIR}/${dll}" "${CMAKE_BINARY_DIR}/bin/${dll}" COPYONLY)
    endif()
endforeach()
