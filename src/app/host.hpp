#pragma once

#include <functional>
#include <string>

namespace inkcanvas {

struct TextPromptRequest {
    int prompt_id = 0; // Pass this back to the workspace's onTextInput().
    std::string title;
    std::string initial_value;
    int max_len = 120;
};

// Callbacks let PocketBook and host tests provide the same services.
struct PlatformHost {
    std::function<void()> requestExit;
    std::function<void()> presentImmediate;
    std::function<bool()> navigationReady;
    std::function<bool()> hasPendingInput;
    std::function<bool()> displayStalled;
    std::function<void(const TextPromptRequest&)> requestTextInput;
    bool periodicTicks = false;
    bool nativeTextAvailable = false;
};

} // namespace inkcanvas
