#pragma once

#include "ebc_sim.hpp"
#include "input/pointer.hpp"
#include "platform/inkview_bridge.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <deque>
#include <vector>

namespace pb1030emu {

using inkcanvas::IvPointer;
using inkcanvas::kBtnStylus;
using inkcanvas::kMtSectionLen;
using inkcanvas::kToolPen;
using inkcanvas::kToolRubber;

// Simulates InkView 6.11's 20-container, 16-section, MT_SECTION_LEN=3 queue.
class TouchQueue {
public:
    static constexpr size_t kContainerQueueLen = 20;
    static constexpr size_t kMaxSectionsPerContainer = 16;

    struct Section {
        std::array<IvPointer, kMtSectionLen> slots{};
    };

    struct Container {
        std::vector<Section> sections;
        bool inUse = false;
    };

    std::array<Container, kContainerQueueLen> containers{};
    std::deque<unsigned> pending;
    unsigned nextAlloc = 0;
    int openContainer = -1;
    uint64_t overflowCount = 0;

    void clear() {
        for (auto& c : containers) {
            c.sections.clear();
            c.inUse = false;
        }
        pending.clear();
        openContainer = -1;
        nextAlloc = 0;
    }

    unsigned ensureOpenContainer() {
        if (openContainer >= 0) return unsigned(openContainer);
        for (size_t k = 0; k < kContainerQueueLen; ++k) {
            unsigned idx = (nextAlloc + unsigned(k)) % unsigned(kContainerQueueLen);
            if (!containers[idx].inUse) {
                containers[idx].sections.clear();
                containers[idx].inUse = true;
                openContainer = int(idx);
                nextAlloc = (idx + 1) % unsigned(kContainerQueueLen);
                return idx;
            }
        }
        // All 20 containers are occupied; substitute in the most recent pending one.
        unsigned fallback = pending.empty() ? 0 : pending.back();
        openContainer = int(fallback);
        ++overflowCount;
        std::fprintf(stderr,
                     "[emu] (mt_push_mtsection_to_current_container)full container #%02u, last pointer will be substituted\n",
                     fallback);
        return fallback;
    }

    void pushSection(const IvPointer sec[kMtSectionLen]) {
        unsigned idx = ensureOpenContainer();
        auto& c = containers[idx];
        Section copy;
        for (int i = 0; i < kMtSectionLen; ++i) copy.slots[i] = sec[i];
        if (c.sections.size() >= kMaxSectionsPerContainer) {
            c.sections.back() = copy;
            ++overflowCount;
            std::fprintf(stderr,
                         "[emu] (mt_push_mtsection_to_current_container)full container #%02u, last pointer will be substituted\n",
                         idx);
            return;
        }
        c.sections.push_back(copy);
    }

    int flushOpenContainer() {
        if (openContainer < 0) return -1;
        unsigned idx = unsigned(openContainer);
        openContainer = -1;
        if (containers[idx].sections.empty()) {
            containers[idx].inUse = false;
            return -1;
        }
        pending.push_back(idx);
        return int(idx);
    }

    int popPending() {
        if (pending.empty()) return -1;
        unsigned idx = pending.front();
        pending.pop_front();
        return int(idx);
    }

    void releaseContainer(unsigned idx) {
        if (idx >= kContainerQueueLen) return;
        containers[idx].sections.clear();
        containers[idx].inUse = false;
    }

    unsigned length(unsigned idx) const {
        if (idx >= kContainerQueueLen) return 0;
        return unsigned(containers[idx].sections.size());
    }

    IvPointer* section(unsigned idx, unsigned secIdx) {
        if (idx >= kContainerQueueLen) return nullptr;
        auto& secs = containers[idx].sections;
        if (secIdx >= secs.size()) return nullptr;
        return secs[secIdx].slots.data();
    }

    IvPointer* firstSection(unsigned idx) { return section(idx, 0); }

    int pendingCount() const { return int(pending.size()); }
};

enum class ContactRole : uint8_t { Stylus = 0, Palm = 1, Sleeve = 2, Finger = 3 };

struct VisualContact {
    float x = 0;
    float y = 0;
    ContactRole role = ContactRole::Stylus;
};

// Deterministic palm, t-shirt sleeve, and finger-tap chaos simulator.
class HandSimulator {
public:
    bool barePalm = false;
    bool tShirtSleeve = false;
    bool fingerTaps = false;
    bool stylusEraser = false;

    uint32_t rng = 0x51C0DE23u;

    // Last anchor used so palm stays planted when stylus lifts.
    float anchorX = 520.0f;
    float anchorY = 820.0f;

    std::vector<VisualContact> lastVisuals;

    int64_t nextPalmUpdateMs = 0;
    int palmCount = 2;
    std::array<float, 4> palmOx{190, 260, 320, 240};
    std::array<float, 4> palmOy{160, 210, 175, 290};

    int64_t nextSleeveToggleMs = 0;
    bool sleeveOn = false;
    int sleeveCount = 1;

    int64_t nextFingerEventMs = 0;
    int64_t fingerLiftAtMs = 0;
    int fingerCount = 0;
    std::array<float, 3> fingerX{};
    std::array<float, 3> fingerY{};

    uint32_t nextRand() {
        rng = rng * 1664525u + 1013904223u;
        return rng;
    }

    float randRange(float lo, float hi) {
        return lo + (float(nextRand() & 0xFFFFu) / 65535.0f) * (hi - lo);
    }

    static IvPointer makeStylus(float x, float y, int pressure, int tiltX, int tiltY,
                                int64_t nowMs, bool eraser) {
        IvPointer p{};
        p.active = true;
        p.x = std::clamp(int(std::lround(x)), 0, EbcSim::kWidth - 1);
        p.y = std::clamp(int(std::lround(y)), 0, EbcSim::kHeight - 1);
        p.pressure = std::clamp(pressure, 1, 4095);
        p.tilt_x = std::clamp(tiltX, -9000, 9000);
        p.tilt_y = std::clamp(tiltY, -9000, 9000);
        p.devtype = 2; // TP_DIGITIZER
        p.tools = eraser ? (kToolRubber | kBtnStylus) : kToolPen;
        p.timems = nowMs;
        return p;
    }

    static IvPointer makeCap(float x, float y, int64_t nowMs) {
        IvPointer p{};
        p.active = true;
        p.x = std::clamp(int(std::lround(x)), 0, EbcSim::kWidth - 1);
        p.y = std::clamp(int(std::lround(y)), 0, EbcSim::kHeight - 1);
        p.pressure = 0;
        p.tilt_x = 0;
        p.tilt_y = 0;
        p.devtype = 1; // TP_CAPACITIVE
        p.tools = 0;
        p.timems = nowMs;
        return p;
    }

    // Generate one or more MT_SECTION_LEN=3 sections reflecting the current
    // stylus/finger input plus any enabled palm/sleeve/finger-tap chaos.
    void buildSections(bool stylusDown, float sx, float sy, int pressure,
                       int tiltX, int tiltY, bool asFinger, int64_t nowMs,
                       std::vector<std::array<IvPointer, kMtSectionLen>>& outSections) {
        outSections.clear();
        lastVisuals.clear();

        if (stylusDown) {
            anchorX = sx;
            anchorY = sy;
        }

        std::vector<IvPointer> caps;
        auto pushCap = [&](float x, float y, ContactRole role) {
            float cx = std::clamp(x, 60.0f, float(EbcSim::kWidth - 60));
            float cy = std::clamp(y, 60.0f, float(EbcSim::kHeight - 60));
            caps.push_back(makeCap(cx, cy, nowMs));
            lastVisuals.push_back({cx, cy, role});
        };

        if (barePalm) {
            if (nowMs >= nextPalmUpdateMs) {
                nextPalmUpdateMs = nowMs + 45 + int64_t(nextRand() % 85);
                palmCount = 1 + int(nextRand() % 4); // 1..4 contacts shifting/splitting
                for (int i = 0; i < 4; ++i) {
                    palmOx[i] = std::clamp(palmOx[i] + randRange(-22.0f, 22.0f), 170.0f, 380.0f);
                    palmOy[i] = std::clamp(palmOy[i] + randRange(-20.0f, 20.0f), 140.0f, 340.0f);
                }
            }
            for (int i = 0; i < palmCount; ++i)
                pushCap(anchorX + palmOx[i], anchorY + palmOy[i], ContactRole::Palm);
        }

        if (tShirtSleeve) {
            if (nowMs >= nextSleeveToggleMs) {
                nextSleeveToggleMs = nowMs + 10 + int64_t(nextRand() % 26); // 10..35 ms flicker
                sleeveOn = !sleeveOn;
                sleeveCount = 1 + int(nextRand() % 2);
            }
            if (sleeveOn) {
                for (int i = 0; i < sleeveCount; ++i)
                    pushCap(anchorX + 120.0f + i * 110.0f, anchorY + 340.0f + randRange(-25.0f, 25.0f),
                            ContactRole::Sleeve);
            }
        }

        if (fingerTaps) {
            if (fingerCount > 0 && nowMs >= fingerLiftAtMs) {
                fingerCount = 0;
                nextFingerEventMs = nowMs + 120 + int64_t(nextRand() % 240);
            } else if (fingerCount == 0 && nowMs >= nextFingerEventMs) {
                fingerCount = 1 + int(nextRand() % 3); // 1..3 fingers
                fingerLiftAtMs = nowMs + 40 + int64_t(nextRand() % 81); // 40..120 ms
                for (int i = 0; i < fingerCount; ++i) {
                    fingerX[i] = std::clamp(anchorX - 180.0f + i * 120.0f + randRange(-40.0f, 40.0f),
                                            100.0f, float(EbcSim::kWidth - 100));
                    fingerY[i] = std::clamp(anchorY + 260.0f + randRange(-80.0f, 80.0f),
                                            120.0f, float(EbcSim::kHeight - 120));
                }
            }
            for (int i = 0; i < fingerCount; ++i)
                pushCap(fingerX[i], fingerY[i], ContactRole::Finger);
        }

        std::array<IvPointer, kMtSectionLen> empty{};
        if (!stylusDown) {
            if (caps.empty()) {
                outSections.push_back(empty);
                return;
            }
            for (size_t i = 0; i < caps.size(); i += kMtSectionLen) {
                auto sec = empty;
                for (int slot = 0; slot < kMtSectionLen && i + size_t(slot) < caps.size(); ++slot)
                    sec[slot] = caps[i + size_t(slot)];
                outSections.push_back(sec);
            }
            return;
        }

        IvPointer primary = asFinger
            ? makeCap(sx, sy, nowMs)
            : makeStylus(sx, sy, pressure, tiltX, tiltY, nowMs, stylusEraser);
        lastVisuals.push_back({sx, sy, asFinger ? ContactRole::Finger : ContactRole::Stylus});

        if (caps.size() <= kMtSectionLen - 1) {
            auto sec = empty;
            sec[0] = primary;
            for (size_t i = 0; i < caps.size(); ++i) sec[i + 1] = caps[i];
            outSections.push_back(sec);
        } else {
            // MT_SECTION_LEN=3 slot overflow: emit capacitive-only section FIRST,
            // then stylus section, faithfully reproducing real PB1030 dual-evdev contention.
            auto capSec = empty;
            for (int i = 0; i < kMtSectionLen && size_t(i) < caps.size(); ++i)
                capSec[i] = caps[i];
            outSections.push_back(capSec);

            auto stySec = empty;
            stySec[0] = primary;
            for (size_t i = kMtSectionLen; i < caps.size() && (i - kMtSectionLen + 1) < kMtSectionLen; ++i)
                stySec[i - kMtSectionLen + 1] = caps[i];
            outSections.push_back(stySec);
        }
    }
};

} // namespace pb1030emu
