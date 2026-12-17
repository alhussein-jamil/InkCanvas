#pragma once

#include "../gfx/surface.hpp"
#include "../input/pointer.hpp"
#include "../ui/chrome.hpp"
#include "host.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace inkcanvas {

// Abstract interface for a full-screen interactive workspace (e.g., Notes today, Reader later).
// Platform hosts and AppShell interact only with this contract.
class WorkspaceView {
public:
    virtual ~WorkspaceView() = default;

    virtual const char* id() const = 0;

    virtual void init(int w, int h, const std::string& data_dir, PlatformHost& host) = 0;
    virtual void resize(int w, int h) = 0;
    virtual void setNativeTextAvailable(bool available) = 0;

    virtual void onPointerFrame(const std::vector<PointerSample>& frame, int64_t now) = 0;
    virtual void onKey(int key, int64_t now) = 0;
    virtual void onTick(int64_t now) = 0;
    virtual void onTextInput(int prompt_id, const std::string& value, bool accepted) = 0;
    virtual void suspend() = 0;

    virtual bool idle() const = 0;
    virtual bool activeStylus() const { return false; }
    virtual void rebuildFull(RefreshKind kind = RefreshKind::Partial) = 0;
    virtual RefreshRequest consumeRefresh() = 0;

    virtual const Surface8& framebuffer() const = 0;
    virtual const std::vector<NativeLabel>& nativeLabels() const = 0;
    virtual int uiPx(int units) const = 0;
};

} // namespace inkcanvas
