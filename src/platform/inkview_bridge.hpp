#pragma once

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <type_traits>

namespace inkcanvas {

// These layouts and values must match pocketbook-inkview/611/inkview.h (InkView 6.11).
struct IvCanvas {
    int width;
    int height;
    int scanline;
    int depth;
    int clipx1, clipx2;
    int clipy1, clipy2;
    uint8_t* addr;
};

struct IvControlPanel { int flags; };

struct IvPointer {
    bool active;
    int x;
    int y;
    int pressure;  // 0..4095
    int tilt_x;    // -9000..+9000
    int tilt_y;
    int devtype;   // 1 = TP_CAPACITIVE, 2 = TP_DIGITIZER
    uint32_t tools;
    long long timems;
};

constexpr int kMtSectionLen = 3;

constexpr int kEvtInit         = 21;
constexpr int kEvtExit         = 22;
constexpr int kEvtShow         = 23;
constexpr int kEvtHide         = 24;
constexpr int kEvtKeyPress     = 25;
constexpr int kEvtPointerUp    = 29;
constexpr int kEvtPointerDown  = 30;
constexpr int kEvtPointerMove  = 31;
constexpr int kEvtOrientation  = 32;
constexpr int kEvtMtSync       = 39;
constexpr int kEvtRepaint      = 43;
constexpr int kEvtPointerDrag  = 44;
constexpr int kEvtPointerCancel = 45;
constexpr int kEvtControlPanelAboutToOpen = 94;
constexpr int kEvtForeground   = 151;
constexpr int kEvtBackground   = 152;

constexpr int kUpdWaitBefore = (1 << 20);
constexpr int kUpdHandwrite  = (1 << 24);

using IvHandler = int (*)(int type, int par1, int par2);
using IvTimerProc = void (*)();

struct InkViewCapabilities {
    bool multiTouch = false;
    bool touchSections = false;
    bool pressure = false;
    bool tilt = false;
    bool hardwareTimestampField = false;
    bool handwriteUpdate = false;
    bool waitUpdate = false;
    bool edgeGestureApi = false;
    bool keyboardApi = false;
};

namespace detail {

// PocketBook's libhwconfig.so epdc_neon_* routines (firmware 6.10/6.11,
// KOReader #16491) clobber callee-saved ARMv7 VFP/NEON registers d8-d15
// without restoring them. Keep every libinkview display/drawing call behind
// a non-inlined barrier that declares those registers clobbered so the
// compiler saves and restores live values even under -flto=auto.
template <typename Ret, typename... Args, typename... CallArgs>
[[gnu::noinline]] Ret callProtected(Ret (*fn)(Args...), CallArgs... args) {
    if constexpr (std::is_void_v<Ret>) {
        fn(args...);
#if defined(__arm__) && (defined(__ARM_NEON) || defined(__VFP_FP__))
        asm volatile("" ::: "d8", "d9", "d10", "d11", "d12", "d13", "d14", "d15", "memory");
#endif
    } else {
        Ret result = fn(args...);
#if defined(__arm__) && (defined(__ARM_NEON) || defined(__VFP_FP__))
        asm volatile("" ::: "d8", "d9", "d10", "d11", "d12", "d13", "d14", "d15", "memory");
#endif
        return result;
    }
}

} // namespace detail

struct InkViewAPI {
    void* handle = nullptr;
    InkViewCapabilities capabilities;

    void (*InkViewMain)(IvHandler) = nullptr;
    const char* (*DefaultFont)(int) = nullptr;
    void* (*OpenFont)(const char*, int, int) = nullptr;
    const void* (*GetFont)() = nullptr;
    void (*SetFont)(const void*, int) = nullptr;
    void (*CloseFont)(void*) = nullptr;
    char* (*DrawTextRect)(int, int, int, int, const char*, int) = nullptr;
    // InkView 6.11 inkview/global_gesture.h (area, flags).
    int (*GetGestureFlags)(int, int) = nullptr;
    void (*SetGestureState)(int, int) = nullptr;
    void (*OpenControlPanel)(IvControlPanel*) = nullptr;
    void (*OpenMainMenu)() = nullptr;
    void (*SetPanelType)(int) = nullptr;
    void (*OpenKeyboard)(const char*, char*, int, int, void (*)(char*)) = nullptr;
    void (*OpenScreen)() = nullptr;
    void (*CloseApp)() = nullptr;
    int  (*ScreenWidth)() = nullptr;
    int  (*ScreenHeight)() = nullptr;
    int  (*GetCurrentTask)() = nullptr;
    IvCanvas* (*GetCanvas)() = nullptr;
    IvCanvas* (*GetTaskFramebuffer)(int) = nullptr;
    void (*ReleaseTaskFramebuffer)(IvCanvas*) = nullptr;

    enum class HandwriteApi : uint8_t { Auto, DynamicBW, PartialBW, Handwrite, DynamicA2 };
    HandwriteApi hwApi = HandwriteApi::Auto;

    // Display updates, fastest first
    void (*PartialUpdateHandwrite)(int, int, int, int) = nullptr;
    void (*DynamicUpdateA2)(int, int, int, int) = nullptr;
    void (*DynamicUpdateBW)(int, int, int, int) = nullptr;
    void (*DynamicUpdate)(int, int, int, int) = nullptr;
    void (*PartialUpdateBW)(int, int, int, int) = nullptr;
    void (*PartialUpdate)(int, int, int, int) = nullptr;
    void (*FullUpdate)() = nullptr;
    void (*UpdateEx)(int, int, int, int, int) = nullptr;
    void (*ExitUpdateA2)() = nullptr;
    void (*WaitForUpdateComplete)() = nullptr;
    int  (*IsInA2Update)() = nullptr;
    int  (*IsUpdateInProcess)() = nullptr;

    // Touch and stylus
    int (*PendingHwEventsCount)() = nullptr;
    IvPointer* (*GetTouchInfoI)(unsigned int) = nullptr;
    unsigned int (*GetTouchContainerLength)(unsigned int) = nullptr;
    IvPointer* (*GetTouchSection)(unsigned int, unsigned int) = nullptr;

    void (*SetWeakTimer)(const char*, IvTimerProc, int) = nullptr;

    bool load() {
        handle = dlopen("libinkview.so", RTLD_LAZY | RTLD_GLOBAL);
        if (!handle) handle = dlopen("/usr/lib/libinkview.so", RTLD_LAZY | RTLD_GLOBAL);
        if (!handle) handle = dlopen("/ebrmain/lib/libinkview.so", RTLD_LAZY | RTLD_GLOBAL);
        if (!handle) return false;

        auto sym = [&](auto& fn, const char* name) {
            using FnType = std::remove_reference_t<decltype(fn)>;
            fn = reinterpret_cast<FnType>(dlsym(handle, name));
        };

        sym(InkViewMain, "InkViewMain");
        sym(DefaultFont, "iv_get_default_font");
        sym(OpenFont, "OpenFont");
        sym(GetFont, "GetFont");
        sym(SetFont, "SetFont");
        sym(CloseFont, "CloseFont");
        sym(DrawTextRect, "DrawTextRect");
        sym(GetGestureFlags, "iv_global_gesture_get_current_flags");
        sym(SetGestureState, "iv_global_gesture_set_state");
        sym(OpenControlPanel, "OpenControlPanel");
        sym(OpenMainMenu, "OpenMainMenu");
        sym(SetPanelType, "SetPanelType");
        sym(OpenKeyboard, "OpenKeyboard");
        sym(OpenScreen, "OpenScreen");
        sym(CloseApp, "CloseApp");
        sym(ScreenWidth, "ScreenWidth");
        sym(ScreenHeight, "ScreenHeight");
        sym(GetCurrentTask, "GetCurrentTask");
        sym(GetCanvas, "GetCanvas");
        sym(GetTaskFramebuffer, "GetTaskFramebuffer");
        sym(ReleaseTaskFramebuffer, "ReleaseTaskFramebuffer");

        sym(PartialUpdateHandwrite, "PartialUpdateHandwrite");
        sym(DynamicUpdateA2, "DynamicUpdateA2");
        sym(DynamicUpdateBW, "DynamicUpdateBW");
        sym(DynamicUpdate, "DynamicUpdate");
        sym(PartialUpdateBW, "PartialUpdateBW");
        sym(PartialUpdate, "PartialUpdate");
        sym(FullUpdate, "FullUpdate");
        sym(UpdateEx, "UpdateEx");
        sym(ExitUpdateA2, "ExitUpdateA2");
        sym(WaitForUpdateComplete, "WaitForUpdateComplete");
        sym(IsInA2Update, "IsInA2Update");
        sym(IsUpdateInProcess, "IsUpdateInProcess");

        sym(PendingHwEventsCount, "PendingHwEventsCount");
        sym(GetTouchInfoI, "GetTouchInfoI");
        sym(GetTouchContainerLength, "GetTouchContainerLength");
        sym(GetTouchSection, "GetTouchSection");

        sym(SetWeakTimer, "SetWeakTimer");

        hwApi = HandwriteApi::Auto;
        if (const char* env = std::getenv("INKCANVAS_HW_API")) {
            if (std::strcmp(env, "dynbw") == 0) hwApi = HandwriteApi::DynamicBW;
            else if (std::strcmp(env, "partbw") == 0) hwApi = HandwriteApi::PartialBW;
            else if (std::strcmp(env, "handwrite") == 0) hwApi = HandwriteApi::Handwrite;
            else if (std::strcmp(env, "a2") == 0) hwApi = HandwriteApi::DynamicA2;
        }

        capabilities.touchSections = GetTouchContainerLength != nullptr && GetTouchSection != nullptr;
        capabilities.multiTouch = capabilities.touchSections || GetTouchInfoI != nullptr;
        capabilities.pressure = capabilities.multiTouch;
        capabilities.tilt = capabilities.pressure;
        capabilities.hardwareTimestampField = capabilities.pressure;
        capabilities.handwriteUpdate = DynamicUpdateBW != nullptr ||
                                       PartialUpdateBW != nullptr ||
                                       PartialUpdateHandwrite != nullptr ||
                                       UpdateEx != nullptr ||
                                       DynamicUpdateA2 != nullptr ||
                                       DynamicUpdate != nullptr ||
                                       PartialUpdate != nullptr;
        capabilities.waitUpdate = WaitForUpdateComplete != nullptr;
        capabilities.edgeGestureApi = GetGestureFlags && SetGestureState;
        capabilities.keyboardApi = OpenKeyboard != nullptr;

        return InkViewMain != nullptr && OpenScreen != nullptr;
    }

    char* drawTextRect(int x, int y, int w, int h, const char* text, int flags) const {
        if (!DrawTextRect) return nullptr;
        return detail::callProtected(DrawTextRect, x, y, w, h, text, flags);
    }

    void waitForUpdateComplete() const {
        if (WaitForUpdateComplete) detail::callProtected(WaitForUpdateComplete);
    }

    void exitUpdateA2() const {
        if (ExitUpdateA2) detail::callProtected(ExitUpdateA2);
    }

    const char* handwritePathName() const {
        switch (hwApi) {
        case HandwriteApi::DynamicBW:
            if (DynamicUpdateBW) return "DynamicUpdateBW";
            break;
        case HandwriteApi::PartialBW:
            if (PartialUpdateBW) return "PartialUpdateBW";
            break;
        case HandwriteApi::Handwrite:
            if (PartialUpdateHandwrite) return "PartialUpdateHandwrite";
            if (UpdateEx) return "UpdateEx(kUpdHandwrite)";
            break;
        case HandwriteApi::DynamicA2:
            if (DynamicUpdateA2) return "DynamicUpdateA2";
            break;
        case HandwriteApi::Auto:
            break;
        }
        if (PartialUpdateBW) return "PartialUpdateBW";
        if (DynamicUpdateBW) return "DynamicUpdateBW";
        if (PartialUpdateHandwrite) return "PartialUpdateHandwrite";
        if (UpdateEx) return "UpdateEx(kUpdHandwrite)";
        if (DynamicUpdateA2) return "DynamicUpdateA2";
        if (DynamicUpdate) return "DynamicUpdate";
        return "fallback";
    }

    // Prefer PartialUpdateBW (WAVEFORM_DU on UPDATE_MODE_PARTIAL with collision
    // recovery enabled) over DynamicUpdateBW (sets UPD_NOREFRESH) and
    // PartialUpdateHandwrite (UPDATE_MODE_HANDWRITE). INKCANVAS_HW_API can override.
    void updateHandwrite(int x, int y, int w, int h) const {
        if (w <= 0 || h <= 0) return;
        switch (hwApi) {
        case HandwriteApi::DynamicBW:
            if (DynamicUpdateBW) { detail::callProtected(DynamicUpdateBW, x, y, w, h); return; }
            break;
        case HandwriteApi::PartialBW:
            if (PartialUpdateBW) { detail::callProtected(PartialUpdateBW, x, y, w, h); return; }
            break;
        case HandwriteApi::Handwrite:
            if (PartialUpdateHandwrite) { detail::callProtected(PartialUpdateHandwrite, x, y, w, h); return; }
            if (UpdateEx) { detail::callProtected(UpdateEx, x, y, w, h, kUpdHandwrite); return; }
            break;
        case HandwriteApi::DynamicA2:
            if (DynamicUpdateA2) { detail::callProtected(DynamicUpdateA2, x, y, w, h); return; }
            break;
        case HandwriteApi::Auto:
            break;
        }
        if (PartialUpdateBW) {
            detail::callProtected(PartialUpdateBW, x, y, w, h);
        } else if (DynamicUpdateBW) {
            detail::callProtected(DynamicUpdateBW, x, y, w, h);
        } else if (PartialUpdateHandwrite) {
            detail::callProtected(PartialUpdateHandwrite, x, y, w, h);
        } else if (UpdateEx) {
            detail::callProtected(UpdateEx, x, y, w, h, kUpdHandwrite);
        } else if (DynamicUpdateA2) {
            detail::callProtected(DynamicUpdateA2, x, y, w, h);
        } else if (DynamicUpdate) {
            detail::callProtected(DynamicUpdate, x, y, w, h);
        } else if (PartialUpdate) {
            detail::callProtected(PartialUpdate, x, y, w, h);
        }
    }

    void updateFast(int x, int y, int w, int h) const {
        if (w <= 0 || h <= 0) return;
        if (UpdateEx && DynamicUpdateA2 && IsInA2Update) {
            // Leave collision recovery enabled. DisplayPresenter paces submissions.
            constexpr int a2 = 4, enterA2 = 6;
            detail::callProtected(UpdateEx, x, y, w, h, inA2() ? a2 : enterA2);
        } else if (DynamicUpdateA2) {
            detail::callProtected(DynamicUpdateA2, x, y, w, h);
        } else if (DynamicUpdateBW) {
            detail::callProtected(DynamicUpdateBW, x, y, w, h);
        } else if (DynamicUpdate) {
            detail::callProtected(DynamicUpdate, x, y, w, h);
        } else if (PartialUpdate) {
            detail::callProtected(PartialUpdate, x, y, w, h);
        }
    }

    // A non-A2 update also ends InkView's A2 mode, without ExitUpdateA2's full-screen flash.
    void updatePartial(int x, int y, int w, int h) const {
        if (w <= 0 || h <= 0) return;
        if (PartialUpdate) {
            detail::callProtected(PartialUpdate, x, y, w, h);
        } else if (FullUpdate) {
            detail::callProtected(FullUpdate);
        }
    }

    void updateFull() const {
        if (FullUpdate) detail::callProtected(FullUpdate);
        else if (ExitUpdateA2) detail::callProtected(ExitUpdateA2);
    }

    bool inA2() const { return IsInA2Update && IsInA2Update(); }
};

} // namespace inkcanvas
