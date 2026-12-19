#pragma once

#include "../input/pointer.hpp"
#include "inkview_bridge.hpp"

namespace inkcanvas {

// InkView can arm a swipe before delivering its first sample. Own both
// edges throughout the foreground session and dispatch only on release.
class EdgeNavigation {
    enum class State { Idle, Rejected, Top, Bottom };
    State state = State::Idle;
    int saved[2] = {-1, -1};
    int slot = -1;
    float x = 0, y = 0;
    bool ready = false;

public:
    void acquire(const InkViewAPI& iv) {
        if (!iv.capabilities.edgeGestureApi) return;
        for (int i = 0; i < 2; ++i) {
            if (i == 0 ? !iv.OpenControlPanel : !iv.OpenMainMenu) continue;
            int flags = iv.GetGestureFlags(i, 3);
            if (flags < 0) continue;
            if (saved[i] < 0) saved[i] = flags;
            if (flags) iv.SetGestureState(i, 0);
        }
    }

    void restore(const InkViewAPI& iv) {
        for (int i = 0; i < 2; ++i) {
            if (saved[i] >= 0) iv.SetGestureState(i, saved[i]);
            saved[i] = -1;
        }
        reset();
    }

    bool rejected() const { return state == State::Rejected; }
    void reset() { state = State::Idle; ready = false; }
    void cancel() { state = State::Rejected; }

    void observe(const std::vector<PointerSample>& frame, int height, int edge) {
        if (rejected()) return;
        if (frame.size() != 1) return cancel();
        const auto& p = frame.front();
        if (!validContact(p) || p.dev != InputDevKind::Capacitive ||
            StylusClassifier::explicitStylus(p) || p.source != PointerSource::InkViewMt)
            return cancel();
        if (state == State::Idle) {
            if (p.y < edge && saved[0] > 0) state = State::Top;
            else if (p.y >= height - edge && saved[1] > 0) state = State::Bottom;
            else return cancel();
            slot = p.slot;
            x = p.x;
            y = p.y;
            ready = false;
        }
        if (p.slot != slot) return cancel();
        float distance = state == State::Top ? p.y - y : y - p.y;
        ready = distance >= 3 * edge && distance > std::abs(p.x - x);
    }

    void release(const InkViewAPI& iv) {
        const auto action = state;
        const bool fire = ready;
        reset();
        if (!fire) return;
        if (action == State::Top && iv.OpenControlPanel) {
            IvControlPanel panel{};
            iv.OpenControlPanel(&panel);
        } else if (action == State::Bottom && iv.OpenMainMenu) {
            iv.OpenMainMenu();
        }
    }
};

} // namespace inkcanvas
