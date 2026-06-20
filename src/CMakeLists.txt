# ---------------------------------------------------------------------------
# Source target — single GUI executable.
#
# Subsystems are organized as folders, not separate static libraries. The
# binary is small and link-time inlining across module boundaries matters
# for hot paths (capture -> encoder -> buffer).
# ---------------------------------------------------------------------------

set(STEIGER_SOURCES
    main.cpp
    App.cpp
    App.h

    # core/
    core/Result.h
    core/Logger.h
    core/FileLogger.h
    core/FileLogger.cpp
    core/Config.h
    core/Config.cpp
    core/ThreadName.h

    # capture/
    capture/CaptureFrame.h
    capture/CaptureFrame.cpp
    capture/ICaptureSource.h
    capture/TexturePool.h
    capture/TexturePool.cpp
    capture/WgcCaptureSource.h
    capture/WgcCaptureSource.cpp
    capture/DxgiCaptureSource.h
    capture/DxgiCaptureSource.cpp
    capture/CaptureSourceFactory.h
    capture/CaptureSourceFactory.cpp

    # encode/
    encode/EncoderConfig.h
    encode/EncodedPacket.h
    encode/EncodedPacket.cpp
    encode/PacketPool.h
    encode/PacketPool.cpp
    encode/IEncoder.h
    encode/IFrameConverter.h
    encode/NvencEncoder.h
    encode/NvencEncoder.cpp

    # buffer/
    buffer/IReplayBuffer.h
    buffer/ReplayBuffer.h
    buffer/ReplayBuffer.cpp

    # clip/
    clip/ClipMetadata.h
    clip/IClipWriter.h
    clip/Mp4Muxer.h
    clip/Mp4Muxer.cpp
    clip/RetentionPruner.h
    clip/RetentionPruner.cpp

    # hotkey/
    hotkey/HotkeyBinding.h
    hotkey/IHotkeyManager.h
    hotkey/Win32HotkeyManager.h
    hotkey/Win32HotkeyManager.cpp

    # ui/
    ui/Theme.h
    ui/D2DContext.h
    ui/D2DContext.cpp
    ui/Renderer.h
    ui/Renderer.cpp
    ui/ClipBrowser.h
    ui/ClipBrowser.cpp
    ui/TrayIcon.h
    ui/TrayIcon.cpp
    ui/Views.h
    ui/Views.cpp
    ui/MainWindow.h
    ui/MainWindow.cpp

    # platform/
    platform/D3D11Context.h
    platform/D3D11Context.cpp
    platform/WindowsUtils.h
)

set(STEIGER_RESOURCES
    "${CMAKE_SOURCE_DIR}/resources/steiger.rc"
)

add_executable(steiger_replay WIN32
    ${STEIGER_SOURCES}
    ${STEIGER_RESOURCES})

# UTF-8 manifest is embedded via steiger.rc.
target_include_directories(steiger_replay PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}")

target_link_libraries(steiger_replay PRIVATE
    steiger::compiler_options
    FFmpeg::FFmpeg
    NVENC::headers
    # Windows SDK libs
    d3d11
    dxgi
    dxguid
    dwmapi
    windowsapp        # WinRT (Windows.Graphics.Capture)
    runtimeobject
    d2d1
    dwrite
    user32
    gdi32
    shell32
    ole32
    uuid
    winmm
    pathcch
    shlwapi
    advapi32)

set_target_properties(steiger_replay PROPERTIES
    OUTPUT_NAME              "STEiGER Replay"
    VS_DPI_AWARE             "PerMonitor"
    WIN32_EXECUTABLE          TRUE)

target_link_options(steiger_replay PRIVATE
    /SUBSYSTEM:WINDOWS
    # The application manifest is embedded via steiger.rc (1 RT_MANIFEST). Tell
    # the linker not to also synthesize one — duplicate would fail CVT1100.
    /MANIFEST:NO)

source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES ${STEIGER_SOURCES})
