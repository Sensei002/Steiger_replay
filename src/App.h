// ---------------------------------------------------------------------------
// App — top-level composition root.
//
// Owns every long-lived subsystem (capture, encoder, replay buffer, clip
// writer, hotkey manager, UI). Stays small on purpose: it wires interfaces
// together, runs the message loop, and shuts everything down in reverse.
//
// All subsystems are referenced through interfaces declared in their own
// folders; App never depends on a concrete implementation, which keeps this
// class testable and lets us swap (for example) WGC for DXGI capture without
// touching anything else.
// ---------------------------------------------------------------------------

#pragma once

#include <Windows.h>
#include <memory>

namespace steiger
{

class ICaptureSource;
class IEncoder;
class IReplayBuffer;
class IClipWriter;
class IHotkeyManager;
class ILogger;
class Config;

class App
{
public:
    App(HINSTANCE instance, int showCmd) noexcept;
    ~App();

    App(const App&)            = delete;
    App& operator=(const App&) = delete;
    App(App&&)                 = delete;
    App& operator=(App&&)      = delete;

    // Bootstraps subsystems, opens the main window, runs the message loop.
    // Returns the WM_QUIT exit code (or a non-zero error on bootstrap failure).
    int run();

private:
    HINSTANCE instance_;
    int       showCmd_;

    // Pimpl — keeps every subsystem header out of this file so a change in
    // one module doesn't recompile main.cpp and the rest of the world.
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace steiger
