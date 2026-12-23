// Interactive SDL2 desktop emulator for the PocketBook PB1030 (RK3566 /dev/ebc
// + InkView 6.11 dual-device MT_SECTION_LEN=3 / 20-container touch).
// Runs the exact unmodified src/platform/main_pocketbook.cpp binary on x86_64.

#include "ebc_sim.hpp"
#include "touch_sim.hpp"

#include <SDL.h>
#include <SDL_ttf.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

using namespace inkcanvas;
using namespace pb1030emu;

EbcSim g_ebc;
TouchQueue g_touch;
HandSimulator g_hand;

IvHandler g_handler = nullptr;
IvTimerProc g_timerProc = nullptr;
int64_t g_timerDueMs = 0;
bool g_timerActive = false;
int g_edgeFlags[2] = {1, 3};
int g_attachments = 0;
bool g_running = true;
bool g_closed = false;

// UI mode toggles.
bool g_mouseAsFinger = false;
bool g_showOverlay = true;
bool g_leftDown = false;
bool g_rightDown = false;
float g_pointerX = 702.0f;
float g_pointerY = 936.0f;
float g_panStartX = 0.0f;
float g_panStartY = 0.0f;

// SDL state.
SDL_Window* g_window = nullptr;
SDL_Renderer* g_renderer = nullptr;
SDL_Texture* g_glassTex = nullptr;
std::array<SDL_Texture*, EbcSim::kPoolSize> g_poolTex{};
TTF_Font* g_fontSm = nullptr;
TTF_Font* g_fontMd = nullptr;
SDL_Rect g_screenRect{20, 20, 640, 853};
std::vector<uint32_t> g_glassPixels;
std::vector<uint32_t> g_thumbPixels;
static constexpr int kThumbW = 140;
static constexpr int kThumbH = 187;
static constexpr int kHudWidth = 420;

// Interactive OpenKeyboard modal state.
bool g_kbActive = false;
std::string g_kbTitle;
std::string g_kbText;
char* g_kbBuf = nullptr;
int g_kbMaxLen = 0;
void (*g_kbCallback)(char*) = nullptr;

struct HudButton {
    SDL_Rect rect{};
    int id = 0;
    const char* label = "";
    bool active = false;
    bool danger = false;
};
std::vector<HudButton> g_buttons;

enum ButtonId : int {
    BtnPalm = 1,
    BtnSleeve,
    BtnFingers,
    BtnMouseMode,
    BtnEraser,
    BtnOverlay,
    BtnTiming,
    BtnPoison,
    BtnCancel,
    BtnRepaint,
    BtnUndo,
    BtnRedo,
    BtnPrev,
    BtnNext,
    BtnMenu,
    BtnBack,
};

int64_t steadyNowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

uint32_t paperColor(uint8_t shade) {
    // Subtle e-ink paper tint (#f4f2ec white -> #1c1c1c black).
    const uint32_t r = 28 + (uint32_t(shade) * (244 - 28)) / 255;
    const uint32_t g = 28 + (uint32_t(shade) * (242 - 28)) / 255;
    const uint32_t b = 28 + (uint32_t(shade) * (236 - 28)) / 255;
    return 0xFF000000u | (r << 16) | (g << 8) | b;
}

void drawText(TTF_Font* font, const std::string& text, int x, int y, SDL_Color color) {
    if (!font || text.empty() || !g_renderer) return;
    SDL_Surface* surf = TTF_RenderUTF8_Blended(font, text.c_str(), color);
    if (!surf) return;
    SDL_Texture* tex = SDL_CreateTextureFromSurface(g_renderer, surf);
    if (tex) {
        SDL_Rect dst{x, y, surf->w, surf->h};
        SDL_RenderCopy(g_renderer, tex, nullptr, &dst);
        SDL_DestroyTexture(tex);
    }
    SDL_FreeSurface(surf);
}

void drawRectOutline(SDL_Rect r, uint8_t cr, uint8_t cg, uint8_t cb, uint8_t ca = 255, int thick = 2) {
    SDL_SetRenderDrawColor(g_renderer, cr, cg, cb, ca);
    for (int i = 0; i < thick; ++i) {
        SDL_Rect inner{r.x + i, r.y + i, std::max(0, r.w - 2 * i), std::max(0, r.h - 2 * i)};
        SDL_RenderDrawRect(g_renderer, &inner);
    }
}

void drawFilledCircle(int cx, int cy, int radius, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    SDL_SetRenderDrawColor(g_renderer, r, g, b, a);
    for (int dy = -radius; dy <= radius; ++dy) {
        int span = int(std::sqrt(std::max(0, radius * radius - dy * dy)));
        SDL_RenderDrawLine(g_renderer, cx - span, cy + dy, cx + span, cy + dy);
    }
}

void uploadTextures() {
    if (g_ebc.glassDirty && g_glassTex) {
        const size_t total = size_t(EbcSim::kWidth) * EbcSim::kHeight;
        g_glassPixels.resize(total);
        for (size_t i = 0; i < total; ++i) g_glassPixels[i] = paperColor(g_ebc.glass[i]);
        SDL_UpdateTexture(g_glassTex, nullptr, g_glassPixels.data(), EbcSim::kWidth * 4);
        g_ebc.glassDirty = false;
    }
    g_thumbPixels.resize(size_t(kThumbW) * kThumbH);
    for (size_t s = 0; s < EbcSim::kPoolSize; ++s) {
        if (!g_ebc.poolDirty[s] || !g_poolTex[s]) continue;
        const auto& pool = g_ebc.dmaPool[s];
        const auto& mask = g_ebc.foreignMask[s];
        for (int ty = 0; ty < kThumbH; ++ty) {
            int sy = (ty * EbcSim::kHeight) / kThumbH;
            for (int tx = 0; tx < kThumbW; ++tx) {
                int sx = (tx * EbcSim::kWidth) / kThumbW;
                uint8_t px = pool[size_t(sy) * EbcSim::kStride + sx];
                uint32_t col = paperColor(px);
                if (mask[size_t(sy) * EbcSim::kWidth + sx]) {
                    // Light red tint on pixels still carrying foreign data.
                    uint32_t r = std::min<uint32_t>(255, ((col >> 16) & 0xFF) / 2 + 128);
                    uint32_t g = ((col >> 8) & 0xFF) / 2;
                    uint32_t b = (col & 0xFF) / 2;
                    col = 0xFF000000u | (r << 16) | (g << 8) | b;
                }
                g_thumbPixels[size_t(ty) * kThumbW + tx] = col;
            }
        }
        SDL_UpdateTexture(g_poolTex[s], nullptr, g_thumbPixels.data(), kThumbW * 4);
        g_ebc.poolDirty[s] = false;
    }
}

void computeLayout(int winW, int winH) {
    const int availW = std::max(240, winW - kHudWidth - 40);
    const int availH = std::max(320, winH - 36);
    float scale = std::min(float(availW) / EbcSim::kWidth, float(availH) / EbcSim::kHeight);
    int sw = std::max(1, int(EbcSim::kWidth * scale));
    int sh = std::max(1, int(EbcSim::kHeight * scale));
    int sx = (availW - sw) / 2 + 20;
    int sy = (winH - sh) / 2;
    g_screenRect = {sx, sy, sw, sh};
}

void renderFrame() {
    if (!g_renderer) return;
    int winW = 1140, winH = 920;
    SDL_GetRendererOutputSize(g_renderer, &winW, &winH);
    computeLayout(winW, winH);
    uploadTextures();

    const int64_t now = steadyNowMs();
    g_ebc.pruneOps(now);
    g_ebc.pruneOverlays(now, 1400);

    SDL_SetRenderDrawBlendMode(g_renderer, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(g_renderer, 30, 34, 42, 255);
    SDL_RenderClear(g_renderer);

    // E-ink bezel + glass screen.
    SDL_Rect bezel{g_screenRect.x - 10, g_screenRect.y - 10, g_screenRect.w + 20, g_screenRect.h + 20};
    SDL_SetRenderDrawColor(g_renderer, 224, 222, 216, 255);
    SDL_RenderFillRect(g_renderer, &bezel);
    SDL_RenderCopy(g_renderer, g_glassTex, nullptr, &g_screenRect);

    const float sx = float(g_screenRect.w) / EbcSim::kWidth;
    const float sy = float(g_screenRect.h) / EbcSim::kHeight;

    // Optional EBC waveform rect & contact overlay.
    if (g_showOverlay) {
        for (const auto& o : g_ebc.overlays) {
            SDL_Rect rr{
                g_screenRect.x + int(o.rect.x0 * sx),
                g_screenRect.y + int(o.rect.y0 * sy),
                std::max(2, int(o.rect.width() * sx)),
                std::max(2, int(o.rect.height() * sy)),
            };
            int64_t age = std::clamp<int64_t>(now - o.createdMs, 0, 1400);
            uint8_t alpha = uint8_t(220 - (age * 190) / 1400);
            if (o.stalled) drawRectOutline(rr, 255, 72, 72, alpha, 3);
            else if (o.mode == EbcSim::Waveform::Handwrite) drawRectOutline(rr, 76, 158, 255, alpha, 2);
            else if (o.mode == EbcSim::Waveform::FastA2) drawRectOutline(rr, 245, 200, 66, alpha, 2);
            else if (o.mode == EbcSim::Waveform::Partial) drawRectOutline(rr, 78, 209, 128, alpha, 2);
            else if (o.mode == EbcSim::Waveform::Full) drawRectOutline(rr, 210, 110, 255, alpha, 3);
        }
        for (const auto& vc : g_hand.lastVisuals) {
            int cx = g_screenRect.x + int(vc.x * sx);
            int cy = g_screenRect.y + int(vc.y * sy);
            switch (vc.role) {
            case ContactRole::Stylus: drawFilledCircle(cx, cy, 7, 45, 212, 235, 190); break;
            case ContactRole::Palm:   drawFilledCircle(cx, cy, 18, 255, 150, 56, 110); break;
            case ContactRole::Sleeve: drawFilledCircle(cx, cy, 14, 178, 102, 255, 110); break;
            case ContactRole::Finger: drawFilledCircle(cx, cy, 11, 72, 224, 130, 140); break;
            }
        }
    }

    // Right-hand Hardware Inspector HUD.
    const int hx = winW - kHudWidth;
    SDL_Rect hudBg{hx, 0, kHudWidth, winH};
    SDL_SetRenderDrawColor(g_renderer, 38, 43, 52, 255);
    SDL_RenderFillRect(g_renderer, &hudBg);
    SDL_SetRenderDrawColor(g_renderer, 62, 68, 82, 255);
    SDL_RenderDrawLine(g_renderer, hx, 0, hx, winH);

    SDL_Color fg{232, 236, 242, 255};
    SDL_Color dim{156, 165, 180, 255};
    SDL_Color ok{92, 214, 138, 255};
    SDL_Color warn{255, 196, 78, 255};
    SDL_Color bad{255, 98, 98, 255};

    int y = 14;
    drawText(g_fontMd, "PB1030 RK3566 Emulator", hx + 16, y, fg);
    SDL_Color modeCol = g_ebc.realisticTiming ? ok : warn;
    drawText(g_fontSm, g_ebc.realisticTiming ? "REAL 1x" : "FAST", hx + kHudWidth - 78, y + 3, modeCol);
    y += 30;

    // 4 EBC DMA Buffer Cards.
    drawText(g_fontSm, "Shared /dev/ebc DMA Pool (4 Buffers)", hx + 16, y, dim);
    y += 20;
    const int cardW = 90;
    const int cardH = 120;
    for (size_t i = 0; i < EbcSim::kPoolSize; ++i) {
        int bx = hx + 16 + int(i) * (cardW + 10);
        SDL_Rect dst{bx, y, cardW, cardH};
        SDL_RenderCopy(g_renderer, g_poolTex[i], nullptr, &dst);
        bool active = (i == g_ebc.lastSlot);
        if (active) drawRectOutline(dst, 76, 158, 255, 255, 3);
        else drawRectOutline(dst, 84, 92, 108, 255, 1);
        drawText(g_fontSm, "Buf " + std::to_string(i), bx + 4, y + cardH + 3, fg);
        bool dirty = g_ebc.slotHasForeign[i];
        drawText(g_fontSm, dirty ? "FOREIGN" : "CLEAN", bx + 4, y + cardH + 19, dirty ? bad : ok);
    }
    y += cardH + 44;

    // Live Hardware Telemetry.
    SDL_Rect statsBox{hx + 16, y, kHudWidth - 32, 118};
    SDL_SetRenderDrawColor(g_renderer, 28, 32, 40, 255);
    SDL_RenderFillRect(g_renderer, &statsBox);
    drawRectOutline(statsBox, 64, 72, 86, 255, 1);

    char line[128];
    const bool busy = !g_ebc.activeOps.empty();
    const bool flashing = now < g_ebc.lastStallFlashUntilMs;
    std::snprintf(line, sizeof(line), "State: %-4s  Busy:%d  InA2:%d  Pend:%d",
                  EbcSim::waveformName(g_ebc.lastWaveform), busy ? 1 : 0, g_ebc.inA2 ? 1 : 0,
                  g_touch.pendingCount());
    drawText(g_fontSm, line, hx + 26, y + 10, flashing ? bad : fg);

    std::snprintf(line, sizeof(line), "DU: %-5llu (max stall %lld ms)",
                  static_cast<unsigned long long>(g_ebc.handwriteCalls),
                  static_cast<long long>(g_ebc.maxHandwriteStallMs));
    drawText(g_fontSm, line, hx + 26, y + 32, g_ebc.maxHandwriteStallMs >= 80 ? bad : fg);

    std::snprintf(line, sizeof(line), "GC16: %-4llu (max %lld ms)  A2: %llu",
                  static_cast<unsigned long long>(g_ebc.partialCalls),
                  static_cast<long long>(g_ebc.maxPartialStallMs),
                  static_cast<unsigned long long>(g_ebc.fastCalls));
    drawText(g_fontSm, line, hx + 26, y + 52, fg);

    std::snprintf(line, sizeof(line), "Full: %-3llu  Wait: %-3llu  Overflows: %llu",
                  static_cast<unsigned long long>(g_ebc.fullCalls),
                  static_cast<unsigned long long>(g_ebc.waitCalls),
                  static_cast<unsigned long long>(g_touch.overflowCount));
    drawText(g_fontSm, line, hx + 26, y + 72, g_touch.overflowCount > 0 ? bad : fg);

    std::snprintf(line, sizeof(line), "Stale Leaks: %llu (%llu px)",
                  static_cast<unsigned long long>(g_ebc.staleLeakEvents),
                  static_cast<unsigned long long>(g_ebc.staleLeakPixels));
    drawText(g_fontSm, line, hx + 26, y + 92, g_ebc.staleLeakEvents > 0 ? bad : ok);

    y += 130;

    // Clickable Chaos / Hardware Control Buttons.
    drawText(g_fontSm, "Input & Hardware Controls (click or hotkey)", hx + 16, y, dim);
    y += 22;
    g_buttons.clear();
    const int bw = (kHudWidth - 42) / 2;
    const int bh = 32;
    auto addBtn = [&](int col, int row, int id, const char* label, bool active, bool danger = false) {
        SDL_Rect r{hx + 16 + col * (bw + 10), y + row * (bh + 8), bw, bh};
        g_buttons.push_back({r, id, label, active, danger});
        if (active) SDL_SetRenderDrawColor(g_renderer, 54, 118, 184, 255);
        else if (danger) SDL_SetRenderDrawColor(g_renderer, 112, 48, 52, 255);
        else SDL_SetRenderDrawColor(g_renderer, 52, 58, 70, 255);
        SDL_RenderFillRect(g_renderer, &r);
        drawRectOutline(r, active ? 112 : 84, active ? 182 : 94, active ? 255 : 112, 255, 1);
        drawText(g_fontSm, label, r.x + 8, r.y + 8, fg);
    };

    addBtn(0, 0, BtnPalm, "[P] Bare Palm", g_hand.barePalm);
    addBtn(1, 0, BtnSleeve, "[S] Sleeve Flicker", g_hand.tShirtSleeve);
    addBtn(0, 1, BtnFingers, "[T] Finger Taps", g_hand.fingerTaps);
    addBtn(1, 1, BtnMouseMode, g_mouseAsFinger ? "[F] Mouse: Finger" : "[F] Mouse: Stylus", g_mouseAsFinger);
    addBtn(0, 2, BtnEraser, "[E] Eraser Tip", g_hand.stylusEraser);
    addBtn(1, 2, BtnOverlay, "[V] Overlay", g_showOverlay);
    addBtn(0, 3, BtnTiming, g_ebc.realisticTiming ? "[G] Timing: Real" : "[G] Timing: Fast", !g_ebc.realisticTiming);
    addBtn(1, 3, BtnPoison, "[O] Poison + Resume", false, true);
    addBtn(0, 4, BtnCancel, "[C] PointerCancel", false, true);
    addBtn(1, 4, BtnRepaint, "[R] Repaint Burst", false);
    addBtn(0, 5, BtnUndo, "[U] 2-Finger Undo", false);
    addBtn(1, 5, BtnRedo, "[Y] 3-Finger Redo", false);
    addBtn(0, 6, BtnPrev, "[1] Prev Key", false);
    addBtn(1, 6, BtnNext, "[2] Next Key", false);
    addBtn(0, 7, BtnMenu, "[3] Menu Key", false);
    addBtn(1, 7, BtnBack, "[Esc] Back Key", false);

    drawText(g_fontSm, "L-drag: draw | R-drag: 2F pan | Wheel: zoom", hx + 16, winH - 28, dim);

    // Interactive OpenKeyboard modal overlay.
    if (g_kbActive) {
        SDL_Rect shade{0, 0, winW, winH};
        SDL_SetRenderDrawColor(g_renderer, 0, 0, 0, 150);
        SDL_RenderFillRect(g_renderer, &shade);

        int mw = std::min(560, winW - 60);
        int mh = 136;
        SDL_Rect modal{(winW - mw) / 2, (winH - mh) / 2, mw, mh};
        SDL_SetRenderDrawColor(g_renderer, 42, 47, 58, 255);
        SDL_RenderFillRect(g_renderer, &modal);
        drawRectOutline(modal, 112, 178, 255, 255, 2);
        drawText(g_fontMd, g_kbTitle, modal.x + 18, modal.y + 14, fg);

        SDL_Rect inputBox{modal.x + 18, modal.y + 52, mw - 36, 40};
        SDL_SetRenderDrawColor(g_renderer, 22, 26, 32, 255);
        SDL_RenderFillRect(g_renderer, &inputBox);
        drawRectOutline(inputBox, 96, 110, 134, 255, 1);
        drawText(g_fontMd, g_kbText + "_", inputBox.x + 10, inputBox.y + 8, fg);
        drawText(g_fontSm, "Enter: accept   Esc: cancel", modal.x + 18, modal.y + 104, dim);
    }

    SDL_RenderPresent(g_renderer);
}

void pumpSleepMs(int64_t ms) {
    if (ms <= 0) return;
    const int64_t endMs = steadyNowMs() + ms;
    while (steadyNowMs() < endMs) {
        int64_t rem = endMs - steadyNowMs();
        renderFrame();
        SDL_Delay(uint32_t(std::clamp<int64_t>(rem, 1, 16)));
    }
}

void dispatchSections(const std::vector<std::array<IvPointer, kMtSectionLen>>& sections) {
    if (!g_handler) return;
    for (const auto& sec : sections) g_touch.pushSection(sec.data());
    int idx = g_touch.flushOpenContainer();
    if (idx < 0) return;
    int popped = g_touch.popPending();
    if (popped >= 0) {
        g_handler(kEvtMtSync, popped, 0);
        g_touch.releaseContainer(unsigned(popped));
    }
}

void sendPointer(bool down, float x, float y, bool asFinger) {
    std::vector<std::array<IvPointer, kMtSectionLen>> sections;
    g_hand.buildSections(down, x, y, down ? 2200 : 0, 200, -150, asFinger, steadyNowMs(), sections);
    dispatchSections(sections);
}

void sendMultiTap(int count) {
    if (!g_handler) return;
    int64_t now = steadyNowMs();
    std::array<IvPointer, kMtSectionLen> sec{};
    for (int i = 0; i < count && i < kMtSectionLen; ++i)
        sec[i] = HandSimulator::makeCap(520.0f + i * 160.0f, 920.0f, now);
    dispatchSections({sec});
    SDL_Delay(65);
    std::array<IvPointer, kMtSectionLen> empty{};
    dispatchSections({empty});
}

void sendTwoFingerPan(float x0, float y0, float x1, float y1) {
    if (!g_handler) return;
    int64_t now = steadyNowMs();
    std::array<IvPointer, kMtSectionLen> sec{};
    sec[0] = HandSimulator::makeCap(x0 - 110.0f, y0, now);
    sec[1] = HandSimulator::makeCap(x0 + 110.0f, y0, now);
    dispatchSections({sec});
    sec[0] = HandSimulator::makeCap(x1 - 110.0f, y1, now + 16);
    sec[1] = HandSimulator::makeCap(x1 + 110.0f, y1, now + 16);
    dispatchSections({sec});
}

void sendWheelZoom(float cx, float cy, bool zoomIn) {
    if (!g_handler) return;
    int64_t now = steadyNowMs();
    float s0 = zoomIn ? 120.0f : 220.0f;
    float s1 = zoomIn ? 210.0f : 130.0f;
    std::array<IvPointer, kMtSectionLen> sec{};
    sec[0] = HandSimulator::makeCap(cx - s0, cy, now);
    sec[1] = HandSimulator::makeCap(cx + s0, cy, now);
    dispatchSections({sec});
    sec[0] = HandSimulator::makeCap(cx - s1, cy, now + 16);
    sec[1] = HandSimulator::makeCap(cx + s1, cy, now + 16);
    dispatchSections({sec});
    std::array<IvPointer, kMtSectionLen> empty{};
    dispatchSections({empty});
}

bool mapToScreen(int wx, int wy, float& ox, float& oy) {
    if (wx < g_screenRect.x || wx >= g_screenRect.x + g_screenRect.w ||
        wy < g_screenRect.y || wy >= g_screenRect.y + g_screenRect.h)
        return false;
    ox = float(wx - g_screenRect.x) * EbcSim::kWidth / float(g_screenRect.w);
    oy = float(wy - g_screenRect.y) * EbcSim::kHeight / float(g_screenRect.h);
    return true;
}

void triggerAction(int id) {
    if (!g_handler) return;
    switch (id) {
    case BtnPalm:      g_hand.barePalm = !g_hand.barePalm; break;
    case BtnSleeve:    g_hand.tShirtSleeve = !g_hand.tShirtSleeve; break;
    case BtnFingers:   g_hand.fingerTaps = !g_hand.fingerTaps; break;
    case BtnMouseMode: g_mouseAsFinger = !g_mouseAsFinger; break;
    case BtnEraser:    g_hand.stylusEraser = !g_hand.stylusEraser; break;
    case BtnOverlay:   g_showOverlay = !g_showOverlay; break;
    case BtnTiming:    g_ebc.realisticTiming = !g_ebc.realisticTiming; break;
    case BtnPoison:
        g_handler(kEvtHide, 0, 0);
        g_ebc.poisonPoolWithForeignScreen();
        g_handler(kEvtShow, 0, 0);
        break;
    case BtnCancel:
        g_leftDown = g_rightDown = false;
        g_handler(kEvtPointerCancel, 0, 0);
        break;
    case BtnRepaint:
        for (int i = 0; i < 4; ++i) g_handler(kEvtRepaint, 0, 0);
        break;
    case BtnUndo: sendMultiTap(2); break;
    case BtnRedo: sendMultiTap(3); break;
    case BtnPrev: g_handler(kEvtKeyPress, 24, 0); break;
    case BtnNext: g_handler(kEvtKeyPress, 25, 0); break;
    case BtnMenu: g_handler(kEvtKeyPress, 23, 0); break;
    case BtnBack: g_handler(kEvtKeyPress, 27, 0); break;
    default: break;
    }
}

TTF_Font* openFirstFont(int size) {
    const char* candidates[] = {
        "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationMono-Regular.ttf",
        "/usr/share/fonts/truetype/freefont/FreeSans.ttf",
    };
    for (const char* path : candidates) {
        if (TTF_Font* f = TTF_OpenFont(path, size)) return f;
    }
    return nullptr;
}

void finishKeyboard(bool accept) {
    g_kbActive = false;
    SDL_StopTextInput();
    auto cb = g_kbCallback;
    char* buf = g_kbBuf;
    g_kbCallback = nullptr;
    g_kbBuf = nullptr;
    if (accept && buf && g_kbMaxLen > 0) {
        std::snprintf(buf, size_t(g_kbMaxLen), "%s", g_kbText.c_str());
        if (cb) cb(buf);
    } else if (cb) {
        cb(nullptr);
    }
}

void handleEvent(const SDL_Event& ev) {
    if (ev.type == SDL_QUIT) {
        g_running = false;
        return;
    }
    if (g_kbActive) {
        if (ev.type == SDL_TEXTINPUT) {
            if (int(g_kbText.size() + std::strlen(ev.text.text)) < g_kbMaxLen)
                g_kbText += ev.text.text;
        } else if (ev.type == SDL_KEYDOWN) {
            if (ev.key.keysym.sym == SDLK_RETURN || ev.key.keysym.sym == SDLK_KP_ENTER)
                finishKeyboard(true);
            else if (ev.key.keysym.sym == SDLK_ESCAPE)
                finishKeyboard(false);
            else if (ev.key.keysym.sym == SDLK_BACKSPACE && !g_kbText.empty()) {
                while (!g_kbText.empty() && (uint8_t(g_kbText.back()) & 0xC0) == 0x80)
                    g_kbText.pop_back();
                if (!g_kbText.empty()) g_kbText.pop_back();
            }
        }
        return;
    }

    switch (ev.type) {
    case SDL_KEYDOWN:
        if (ev.key.repeat) break;
        switch (ev.key.keysym.sym) {
        case SDLK_p: triggerAction(BtnPalm); break;
        case SDLK_s: triggerAction(BtnSleeve); break;
        case SDLK_t: triggerAction(BtnFingers); break;
        case SDLK_f: triggerAction(BtnMouseMode); break;
        case SDLK_e: triggerAction(BtnEraser); break;
        case SDLK_v: triggerAction(BtnOverlay); break;
        case SDLK_g: triggerAction(BtnTiming); break;
        case SDLK_o: triggerAction(BtnPoison); break;
        case SDLK_c: triggerAction(BtnCancel); break;
        case SDLK_r: triggerAction(BtnRepaint); break;
        case SDLK_u: triggerAction(BtnUndo); break;
        case SDLK_y: triggerAction(BtnRedo); break;
        case SDLK_1: triggerAction(BtnPrev); break;
        case SDLK_2: triggerAction(BtnNext); break;
        case SDLK_3: triggerAction(BtnMenu); break;
        case SDLK_ESCAPE: triggerAction(BtnBack); break;
        default: break;
        }
        break;

    case SDL_MOUSEBUTTONDOWN: {
        int wx = ev.button.x, wy = ev.button.y;
        for (const auto& btn : g_buttons) {
            if (wx >= btn.rect.x && wx < btn.rect.x + btn.rect.w &&
                wy >= btn.rect.y && wy < btn.rect.y + btn.rect.h) {
                triggerAction(btn.id);
                return;
            }
        }
        float sx = 0, sy = 0;
        if (!mapToScreen(wx, wy, sx, sy)) break;
        g_pointerX = sx;
        g_pointerY = sy;
        if (ev.button.button == SDL_BUTTON_LEFT) {
            g_leftDown = true;
            sendPointer(true, sx, sy, g_mouseAsFinger);
        } else if (ev.button.button == SDL_BUTTON_RIGHT) {
            g_rightDown = true;
            g_panStartX = sx;
            g_panStartY = sy;
        }
        break;
    }

    case SDL_MOUSEMOTION: {
        float sx = 0, sy = 0;
        if (!mapToScreen(ev.motion.x, ev.motion.y, sx, sy)) break;
        g_pointerX = sx;
        g_pointerY = sy;
        if (g_leftDown) {
            sendPointer(true, sx, sy, g_mouseAsFinger);
        } else if (g_rightDown) {
            sendTwoFingerPan(g_panStartX, g_panStartY, sx, sy);
        }
        break;
    }

    case SDL_MOUSEBUTTONUP: {
        if (ev.button.button == SDL_BUTTON_LEFT && g_leftDown) {
            g_leftDown = false;
            sendPointer(false, g_pointerX, g_pointerY, g_mouseAsFinger);
        } else if (ev.button.button == SDL_BUTTON_RIGHT && g_rightDown) {
            g_rightDown = false;
            std::array<IvPointer, kMtSectionLen> empty{};
            dispatchSections({empty});
        }
        break;
    }

    case SDL_MOUSEWHEEL: {
        int wx = 0, wy = 0;
        SDL_GetMouseState(&wx, &wy);
        float sx = 702.0f, sy = 936.0f;
        mapToScreen(wx, wy, sx, sy);
        if (ev.wheel.y != 0) sendWheelZoom(sx, sy, ev.wheel.y > 0);
        break;
    }

    default:
        break;
    }
}

} // namespace

extern "C" {

void OpenScreen() {}
void CloseApp() { g_closed = true; g_running = false; }
int ScreenWidth() { return EbcSim::kWidth; }
int ScreenHeight() { return EbcSim::kHeight; }
int GetCurrentTask() { return 1; }
IvCanvas* GetCanvas() { return &g_ebc.fb; }
IvCanvas* GetTaskFramebuffer(int) { ++g_attachments; return &g_ebc.fb; }
void ReleaseTaskFramebuffer(IvCanvas*) { if (g_attachments > 0) --g_attachments; }

void WaitForUpdateComplete() {
    int64_t now = steadyNowMs();
    g_ebc.waitForUpdateComplete(now, pumpSleepMs);
}

void PartialUpdateHandwrite(int x, int y, int w, int h) {
    int64_t now = steadyNowMs();
    g_ebc.submit(EbcSim::Waveform::Handwrite, {x, y, x + w, y + h}, now, pumpSleepMs);
}

void DynamicUpdateA2(int x, int y, int w, int h) {
    int64_t now = steadyNowMs();
    g_ebc.submit(EbcSim::Waveform::FastA2, {x, y, x + w, y + h}, now, pumpSleepMs);
}

void DynamicUpdateBW(int x, int y, int w, int h) { PartialUpdateHandwrite(x, y, w, h); }
void PartialUpdateBW(int x, int y, int w, int h) { PartialUpdateHandwrite(x, y, w, h); }
void DynamicUpdate(int x, int y, int w, int h) { DynamicUpdateA2(x, y, w, h); }

void PartialUpdate(int x, int y, int w, int h) {
    int64_t now = steadyNowMs();
    g_ebc.submit(EbcSim::Waveform::Partial, {x, y, x + w, y + h}, now, pumpSleepMs);
}

void FullUpdate() {
    int64_t now = steadyNowMs();
    g_ebc.submit(EbcSim::Waveform::Full, {0, 0, EbcSim::kWidth, EbcSim::kHeight}, now, pumpSleepMs);
}

void UpdateEx(int x, int y, int width, int height, int flags) {
    if (flags == kUpdHandwrite) {
        PartialUpdateHandwrite(x, y, width, height);
        return;
    }
    DynamicUpdateA2(x, y, width, height);
}

void ExitUpdateA2() {
    int64_t now = steadyNowMs();
    g_ebc.exitUpdateA2(now, pumpSleepMs);
}

int IsInA2Update() { return g_ebc.inA2 ? 1 : 0; }
int IsUpdateInProcess() { return g_ebc.isUpdateInProcess(steadyNowMs()) ? 1 : 0; }
int PendingHwEventsCount() { return g_touch.pendingCount(); }

unsigned int GetTouchContainerLength(unsigned int index) { return g_touch.length(index); }
IvPointer* GetTouchSection(unsigned int index, unsigned int section) {
    return g_touch.section(index, section);
}
IvPointer* GetTouchInfoI(unsigned int index) { return g_touch.firstSection(index); }

void SetWeakTimer(const char*, IvTimerProc proc, int ms) {
    g_timerProc = proc;
    g_timerDueMs = steadyNowMs() + std::max(0, ms);
    g_timerActive = (proc != nullptr);
}

void SetPanelType(int) {}
void OpenControlPanel(IvControlPanel*) {}
void OpenMainMenu() {}
int iv_global_gesture_get_current_flags(int area, int) {
    return (area >= 0 && area < 2) ? g_edgeFlags[area] : 0;
}
void iv_global_gesture_set_state(int area, int flags) {
    if (area >= 0 && area < 2) g_edgeFlags[area] = flags;
}

void OpenKeyboard(const char* title, char* buf, int maxlen, int, void (*cb)(char*)) {
    g_kbActive = true;
    g_kbTitle = title ? title : "Input";
    g_kbText = buf ? buf : "";
    g_kbBuf = buf;
    g_kbMaxLen = maxlen;
    g_kbCallback = cb;
    SDL_StartTextInput();
}

void InkViewMain(IvHandler handler) {
    g_handler = handler;
    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        std::fprintf(stderr, "PB1030 Emulator: SDL_Init failed: %s\n", SDL_GetError());
        return;
    }
    TTF_Init();
    g_window = SDL_CreateWindow("InkCanvas — PB1030 RK3566 Emulator",
                                SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                1140, 920, SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
    if (!g_window) {
        std::fprintf(stderr, "PB1030 Emulator: SDL_CreateWindow failed: %s\n", SDL_GetError());
        SDL_Quit();
        return;
    }
    g_renderer = SDL_CreateRenderer(g_window, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!g_renderer) g_renderer = SDL_CreateRenderer(g_window, -1, SDL_RENDERER_SOFTWARE);

    g_glassTex = SDL_CreateTexture(g_renderer, SDL_PIXELFORMAT_ARGB8888,
                                   SDL_TEXTUREACCESS_STREAMING, EbcSim::kWidth, EbcSim::kHeight);
    for (auto& tex : g_poolTex) {
        tex = SDL_CreateTexture(g_renderer, SDL_PIXELFORMAT_ARGB8888,
                                SDL_TEXTUREACCESS_STREAMING, kThumbW, kThumbH);
    }
    g_fontSm = openFirstFont(13);
    g_fontMd = openFirstFont(18);

    const char* smokeEnv = std::getenv("INKCANVAS_EMU_SMOKE_MS");
    const int64_t smokeLimitMs = (smokeEnv && smokeEnv[0]) ? std::atoll(smokeEnv) : 0;
    const int64_t startMs = steadyNowMs();

    g_ebc.realisticTiming = true;
    g_ebc.poisonPoolWithForeignScreen();
    g_touch.clear();

    handler(kEvtInit, 0, 0);
    handler(kEvtShow, 0, 0);
    handler(kEvtRepaint, 0, 0);

    while (g_running && !g_closed) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) handleEvent(ev);

        const int64_t now = steadyNowMs();
        if (g_timerActive && g_timerProc && now >= g_timerDueMs) {
            g_timerActive = false;
            IvTimerProc proc = g_timerProc;
            proc();
        }
        renderFrame();

        if (smokeLimitMs > 0 && (steadyNowMs() - startMs) >= smokeLimitMs) {
            std::printf("[PB1030-EMU-SDL SMOKE PASS] rendered cleanly for %lld ms (foreign=%zu leaks=%llu)\n",
                        static_cast<long long>(steadyNowMs() - startMs),
                        g_ebc.foreignBufferCount(),
                        static_cast<unsigned long long>(g_ebc.staleLeakEvents));
            std::fflush(stdout);
            break;
        }
        SDL_Delay(8);
    }

    handler(kEvtExit, 0, 0);

    if (g_fontSm) TTF_CloseFont(g_fontSm);
    if (g_fontMd) TTF_CloseFont(g_fontMd);
    if (g_glassTex) SDL_DestroyTexture(g_glassTex);
    for (auto& tex : g_poolTex) {
        if (tex) SDL_DestroyTexture(tex);
    }
    if (g_renderer) SDL_DestroyRenderer(g_renderer);
    if (g_window) SDL_DestroyWindow(g_window);
    TTF_Quit();
    SDL_Quit();
}

} // extern "C"
