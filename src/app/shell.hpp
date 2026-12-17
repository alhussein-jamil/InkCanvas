#pragma once

#include "host.hpp"
#include "workspace.hpp"

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace inkcanvas {

// Top-level application shell owning the active WorkspaceView and PlatformHost.
// Designed to host multiple switchable workspaces (e.g., Notes + future Reader)
// without coupling platform code to any single workspace implementation.
class AppShell {
public:
    PlatformHost host;

    void setWorkspace(std::unique_ptr<WorkspaceView> ws) {
        if (workspace_ && initialized_) {
            workspace_->suspend();
        }
        workspace_ = std::move(ws);
        if (workspace_ && initialized_) {
            workspace_->setNativeTextAvailable(host.nativeTextAvailable);
            workspace_->init(width_, height_, dataDir_, host);
        }
    }

    WorkspaceView* activeWorkspace() const { return workspace_.get(); }

    void init(int w, int h, const std::string& data_dir) {
        width_ = w;
        height_ = h;
        dataDir_ = data_dir;
        initialized_ = true;
        if (workspace_) {
            workspace_->setNativeTextAvailable(host.nativeTextAvailable);
            workspace_->init(w, h, data_dir, host);
        }
    }

    void resize(int w, int h) {
        width_ = w;
        height_ = h;
        if (workspace_) workspace_->resize(w, h);
    }

    void setNativeTextAvailable(bool available) {
        host.nativeTextAvailable = available;
        if (workspace_) workspace_->setNativeTextAvailable(available);
    }

    void onPointerFrame(const std::vector<PointerSample>& frame, int64_t now) {
        if (workspace_) workspace_->onPointerFrame(frame, now);
    }

    void onKey(int key, int64_t now) {
        if (workspace_) workspace_->onKey(key, now);
    }

    void onTick(int64_t now) {
        if (workspace_) workspace_->onTick(now);
    }

    void onTextInput(int prompt_id, const std::string& value, bool accepted) {
        if (workspace_) workspace_->onTextInput(prompt_id, value, accepted);
    }

    void suspend() {
        if (workspace_) workspace_->suspend();
    }

    bool idle() const { return !workspace_ || workspace_->idle(); }
    bool activeStylus() const { return workspace_ && workspace_->activeStylus(); }

    void rebuildFull(RefreshKind kind = RefreshKind::Partial) {
        if (workspace_) workspace_->rebuildFull(kind);
    }

    RefreshRequest consumeRefresh() {
        return workspace_ ? workspace_->consumeRefresh() : RefreshRequest{};
    }

    const Surface8* surface() const {
        return workspace_ ? &workspace_->framebuffer() : nullptr;
    }

    const std::vector<NativeLabel>& nativeLabels() const {
        static const std::vector<NativeLabel> kEmpty;
        return workspace_ ? workspace_->nativeLabels() : kEmpty;
    }

    int uiPx(int units) const {
        return workspace_ ? workspace_->uiPx(units) : units;
    }

private:
    std::unique_ptr<WorkspaceView> workspace_;
    std::string dataDir_;
    int width_ = 0;
    int height_ = 0;
    bool initialized_ = false;
};

} // namespace inkcanvas
