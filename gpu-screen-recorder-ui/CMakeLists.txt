cmake_minimum_required(VERSION 3.20)
project(gsr-ui LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_subdirectory(depends/mglpp)

set(GSR_STATIC_CPP_RUNTIME
    -static-libgcc
    -static-libstdc++
    -Wl,-Bstatic,--whole-archive
    winpthread
    -Wl,--no-whole-archive,-Bdynamic
)

set(GSR_UI_SOURCES
    src/Theme.cpp
    src/gui/Widget.cpp
    src/gui/ScrollablePage.cpp
    src/gui/Button.cpp
    src/gui/ControllerHotkeyButton.cpp
    src/gui/RadioButton.cpp
    src/gui/Entry.cpp
    src/gui/CheckBox.cpp
    src/gui/ComboBox.cpp
    src/gui/Page.cpp
    src/gui/StaticPage.cpp
    src/gui/PageStack.cpp
    src/gui/List.cpp
    src/gui/Utils.cpp
    src/gui/DropdownButton.cpp
    src/gui/Label.cpp
    src/gui/Image.cpp
    src/gui/LineSeparator.cpp
    src/gui/CustomRendererWidget.cpp
    src/gui/FileChooser.cpp
    src/gui/NavigationBar.cpp
    src/gui/SettingsPage.cpp
    src/gui/ScreenshotSettingsPage.cpp
    src/gui/GlobalSettingsPage.cpp
    src/gui/VideoEditorPage.cpp
    src/gui/VideoEncodingOptions.cpp
    src/gui/VideoPlayerView.cpp
    src/gui/VideoSectionsTimeline.cpp
    src/gui/DirectoryButton.cpp
    src/gui/VolumeSlider.cpp
    src/gui/RecordedVideosPage.cpp
    src/gui/RenderJobsPage.cpp
    src/gui/RecordedVideoGrid.cpp
    src/gui/PlaybackBar.cpp
    src/gui/MediaControls.cpp
    src/gui/VolumeControl.cpp
    src/gui/GsrPage.cpp
    src/gui/FrontPage.cpp
    src/gui/OverlayFrontPage.cpp
    src/gui/WindowedFrontPage.cpp
    src/gui/CaptureRow.cpp
    src/gui/ActionButton.cpp
    src/gui/Subsection.cpp
    src/gui/Tooltip.cpp
    src/GlobalHotkeys/GlobalHotkeysWin32.cpp
    src/GlobalHotkeys/GlobalHotkeysJoystick_win32.cpp
    src/GlobalHotkeys/ControllerHotkeys.cpp
    src/CursorTracker/CursorTrackerWin32.cpp
    src/RegionSelector/RegionSelectorWin32.cpp
    src/DesktopEnvironment/DesktopEnvironmentWin32.cpp
    src/Utils.cpp
    src/WindowUtils_win32.cpp
    src/Clipboard/ClipboardWin32.cpp
    src/Config.cpp
    src/GsrInfo.cpp
    src/Process_win32.cpp
    src/RecordedVideos.cpp
    src/RecordedVideoList.cpp
    src/VideoPlayerProcess_win32.cpp
    src/VideoThumbnails.cpp
    src/VideoEditorJobs.cpp
    src/VideoEditState.cpp
    src/VideoMetadata.cpp
    src/Sha256.cpp
    src/App.cpp
    src/CaptureStatus.cpp
    src/Ui.cpp
    src/OverlayUi_win32.cpp
    src/WindowedUi.cpp
    src/AudioPlayer_win32.cpp
    src/Rpc_win32.cpp
    src/Tray/Tray_win32.cpp
    src/Translation.cpp
    src/main.cpp
)

add_executable(gsr-ui WIN32 ${GSR_UI_SOURCES})
target_include_directories(gsr-ui PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/external"
)
target_compile_definitions(gsr-ui PRIVATE
    GSR_UI_VERSION="2.0.3"
    GSR_UI_RESOURCES_PATH="."
    GSR_UI_TOOLS_PATH="."
    _CRT_SECURE_NO_WARNINGS
    NOMINMAX
)
target_compile_options(gsr-ui PRIVATE -Wall -Wextra -Wno-unused-parameter)
target_link_libraries(gsr-ui PRIVATE
    mglpp
    ${GSR_STATIC_CPP_RUNTIME}
    ws2_32
    winmm
    shell32
    ole32
    mf
    mfplat
    mfuuid
    dwmapi
    advapi32
    gdi32
    user32
    psapi
)

# 1. gsr-ui-cli
add_executable(gsr-ui-cli tools/gsr-ui-cli/main.c)
target_include_directories(gsr-ui-cli PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_compile_definitions(gsr-ui-cli PRIVATE _CRT_SECURE_NO_WARNINGS)
target_link_libraries(gsr-ui-cli PRIVATE -static-libgcc ws2_32 shell32)

# 2. gsr-game-tracker
add_executable(gsr-game-tracker tools/gsr-game-tracker/main_win32.cpp)
target_include_directories(gsr-game-tracker PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_compile_definitions(gsr-game-tracker PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX)
target_link_libraries(gsr-game-tracker PRIVATE ${GSR_STATIC_CPP_RUNTIME} psapi shell32)

# 4. gsr-video-metadata (Media Foundation)
add_executable(gsr-video-metadata tools/gsr-video-metadata/src/main_win32.cpp)
target_include_directories(gsr-video-metadata PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_compile_definitions(gsr-video-metadata PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX)
target_link_libraries(gsr-video-metadata PRIVATE ${GSR_STATIC_CPP_RUNTIME} mfplat mfreadwrite mfuuid ole32 propsys shell32)

# 5. gsr-video-thumbnailer (Media Foundation + stb_image_write)
add_executable(gsr-video-thumbnailer tools/gsr-video-thumbnailer/src/main_win32.cpp)
target_include_directories(gsr-video-thumbnailer PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_SOURCE_DIR}/gpu-screen-recorder/external"
)
target_compile_definitions(gsr-video-thumbnailer PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX)
target_link_libraries(gsr-video-thumbnailer PRIVATE ${GSR_STATIC_CPP_RUNTIME} mfplat mfreadwrite mfuuid ole32 propsys shell32)

# 6. gsr-video-player (Media Foundation + waveOut + AF_UNIX + shared memory)
add_executable(gsr-video-player tools/gsr-video-player/src/main_win32.cpp)
target_include_directories(gsr-video-player PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_compile_definitions(gsr-video-player PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX)
target_link_libraries(gsr-video-player PRIVATE ${GSR_STATIC_CPP_RUNTIME} mfplat mfreadwrite mfuuid ole32 propsys winmm ws2_32 shell32)

# 7. gsr-video-editor (Media Foundation decode + root FFmpeg 9.0 encode/mux)
add_executable(gsr-video-editor tools/gsr-video-editor/src/main_win32.cpp)
target_include_directories(gsr-video-editor PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${FFMPEG_INCLUDE_DIR}"
)
target_link_directories(gsr-video-editor PRIVATE "${FFMPEG_LIB_DIR}")
target_compile_definitions(gsr-video-editor PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX)
target_link_libraries(gsr-video-editor PRIVATE
    avcodec
    avformat
    avutil
    swresample
    swscale
    ${GSR_STATIC_CPP_RUNTIME}
    mfplat
    mfreadwrite
    mfuuid
    dxgi
    ole32
    propsys
    shell32
)

# Copy runtime resources next to gsr-ui.exe in build/bin
add_custom_target(gsr-ui-resources ALL
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/images" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/images"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/shaders" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/shaders"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/translations" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/translations"
    COMMENT "Copying gsr-ui runtime resources (images, shaders, translations)"
)
add_dependencies(gsr-ui gsr-ui-resources)
