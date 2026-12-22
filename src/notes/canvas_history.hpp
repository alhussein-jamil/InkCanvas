#pragma once

#include "note_types.hpp"
#include "objects.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <unordered_set>
#include <utility>
#include <vector>

namespace inkcanvas {

struct HistoryAction {
    enum class Kind : uint8_t {
        AddStrokes,
        RemoveStrokes,
        TransformStrokes,
        Items,
        DocumentMetadata,
    };
    std::optional<std::vector<BoardItem>> items;
    RectF repaintBounds;
    Kind kind = Kind::AddStrokes;
    std::vector<Stroke> strokes;
    std::vector<Stroke> fragments; // replacement pieces after a brush erasure
    size_t inkBytes = 0;
    std::vector<LayerInfo> layers;
    uint32_t activeLayer = 1;
    std::vector<std::pair<uint32_t, uint32_t>> strokeLayers;
    std::vector<uint32_t> itemLayers;
};

inline constexpr size_t kMaxHistoryActions = 200;
inline constexpr size_t kMaxHistoryBytes = 16 * 1024 * 1024;

inline HistoryAction makeMetadataHistoryAction(const std::vector<LayerInfo>& layers,
                                               uint32_t activeLayer) {
    HistoryAction act;
    act.kind = HistoryAction::Kind::DocumentMetadata;
    act.layers = layers;
    act.activeLayer = activeLayer;
    return act;
}

inline size_t strokeHistoryBytes(const Stroke& stroke) {
    return stroke.points.capacity() * sizeof(StrokePoint)
         + stroke.samples.capacity() * sizeof(uint32_t);
}

inline size_t measureHistoryActionInkBytes(const HistoryAction& act) {
    size_t bytes = act.strokeLayers.capacity() * sizeof(std::pair<uint32_t, uint32_t>);
    for (const auto* group : {&act.strokes, &act.fragments}) {
        bytes += group->capacity() * sizeof(Stroke);
        for (const auto& stroke : *group)
            bytes += strokeHistoryBytes(stroke);
    }
    return bytes;
}

// Live additions only need a handle. On undo the history entry takes
// ownership of the points, then transfers them back on redo.
inline void trackHistoryAddition(HistoryAction& act, uint32_t id, const Stroke& ink) {
    auto& handle = act.strokes.emplace_back();
    handle.id = id;
    handle.bounds = ink.bounds;
    act.inkBytes += strokeHistoryBytes(ink);
}

inline RectF historyStackBounds(const std::vector<HistoryAction>& stack) {
    RectF r;
    if (!stack.empty()) {
        r.include(stack.back().repaintBounds);
        if (stack.back().kind != HistoryAction::Kind::TransformStrokes)
            for (const auto& s : stack.back().strokes) r.include(s.bounds);
    }
    return r;
}

// Keep the most recent action on the editing page even for a large clear.
inline size_t trimHistoryStacks(std::vector<HistoryAction>& undoStack,
                                std::vector<HistoryAction>& redoStack,
                                size_t available, bool keepLatest = false) {
    size_t used = 0;
    std::unordered_set<const Surface8*> seen;
    for (auto* stack : {&undoStack, &redoStack}) {
        for (size_t n = stack->size(); n > 0; --n) {
            const auto& action = (*stack)[n-1];
            size_t bytes = action.inkBytes;
            if (action.items) {
                for (const auto& item : *action.items)
                    if (item.bitmap && seen.insert(item.bitmap.get()).second)
                        bytes += item.bitmap->pixels.size();
            }
            if (used + bytes > available && !(keepLatest && n == stack->size())) {
                stack->erase(stack->begin(), stack->begin()+n);
                break;
            }
            used += bytes;
        }
    }
    return used;
}

inline void pushHistoryUndo(std::vector<HistoryAction>& undoStack,
                            std::vector<HistoryAction>& redoStack,
                            HistoryAction act,
                            size_t maxActions = kMaxHistoryActions,
                            size_t maxBytes = kMaxHistoryBytes) {
    if (undoStack.size() >= maxActions) {
        undoStack.erase(undoStack.begin());
    }
    undoStack.push_back(std::move(act));
    redoStack.clear();
    auto& latest = undoStack.back();
    latest.inkBytes += measureHistoryActionInkBytes(latest);
    trimHistoryStacks(undoStack, redoStack, maxBytes, true);
}

} // namespace inkcanvas
