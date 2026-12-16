#pragma once

#include <functional>
#include <string>

namespace inkcanvas {

// Generic on-screen keyboard prompt request (workspace-agnostic)
struct TextPromptRequest {
    int prompt_id = 0;         // Workspace-defined identifier returned to onTextInput()
    std::string title;         // Dialog title shown above keyboard
    std::string initial_value; // Pre-filled text
    int max_len = 120;
};

// Platform host services provided to AppShell and active workspaces.
// Decouples platform entrypoints (PocketBook InkView, desktop mock, tests) from workspace internals.
struct PlatformHost {
    std::function<void()> requestExit;
    std::function<void()> presentImmediate;
    std::function<void(const TextPromptRequest&)> requestTextInput;
    std::function<void(bool blocked)> setSystemEdgesBlocked;
    bool nativeTextAvailable = false;
};

} // namespace inkcanvas
