#pragma once

#include <cstdint>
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
constexpr int kEvtPointer      = 61;
constexpr int kEvtControlPanelAboutToOpen = 94;
constexpr int kEvtForeground   = 151;
constexpr int kEvtBackground   = 152;

constexpr int kUpdHandwrite = (1 << 24);

using IvHandler = int (*)(int type, int par1, int par2);
using IvTimerProc = void (*)();

struct InkViewCapabilities {
    bool multiTouch = false;
    bool touchSections = false;
    bool singlePointerFallback = false;
    bool pressure = false;
    bool tilt = false;
    bool hardwareTimestampField = false;
    bool handwriteUpdate = false;
    bool edgeGestureApi = false;
    bool keyboardApi = false;
};

struct InkViewAPI {
    void* handle = nullptr;
    InkViewCapabilities capabilities;

    void (*InkViewMain)(IvHandler) = nullptr;
    const char* (*DefaultFont)(int)=nullptr;
    void* (*OpenFont)(const char*,int,int)=nullptr;
    const void* (*GetFont)()=nullptr;
    void (*SetFont)(const void*,int)=nullptr;
    void (*CloseFont)(void*)=nullptr;
    char* (*DrawTextRect)(int,int,int,int,const char*,int)=nullptr;
    // InkView 6.11 inkview/global_gesture.h (area, flags).
    int (*GetGestureFlags)(int, int) = nullptr;
    void (*SetPanelType)(int)=nullptr;
    void (*OpenKeyboard)(const char*,char*,int,int,void(*)(char*))=nullptr;
    void (*OpenScreen)() = nullptr;
    void (*CloseApp)() = nullptr;
    int  (*ScreenWidth)() = nullptr;
    int  (*ScreenHeight)() = nullptr;
    int  (*GetOrientation)() = nullptr;
    void (*SetOrientation)(int) = nullptr;
    int  (*GetCurrentTask)() = nullptr;
    IvCanvas* (*GetTaskFramebuffer)(int) = nullptr;
    void (*ReleaseTaskFramebuffer)(IvCanvas*) = nullptr;

    // Display updates, fastest first
    void (*PartialUpdateHandwrite)(int, int, int, int) = nullptr;
    void (*DynamicUpdateA2)(int, int, int, int) = nullptr;
    void (*DynamicUpdateBW)(int, int, int, int) = nullptr;
    void (*DynamicUpdate)(int, int, int, int) = nullptr;
    void (*PartialUpdate)(int, int, int, int) = nullptr;
    void (*FullUpdate)() = nullptr;
    void (*UpdateEx)(int, int, int, int, int) = nullptr;
    void (*ExitUpdateA2)() = nullptr;
    int  (*IsInA2Update)() = nullptr;
    int  (*IsUpdateInProcess)() = nullptr;

    // Touch and stylus
    int (*PendingHwEventsCount)() = nullptr;
    IvPointer* (*GetTouchInfoI)(unsigned int) = nullptr;
    unsigned int (*GetTouchContainerLength)(unsigned int) = nullptr;
    IvPointer* (*GetTouchSection)(unsigned int, unsigned int) = nullptr;

    // Timers & power
    void (*SetHardTimer)(const char*, IvTimerProc, int) = nullptr;
    void (*SetWeakTimer)(const char*, IvTimerProc, int) = nullptr;
    int  (*TouchScreenEnable)(bool) = nullptr;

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
        sym(DefaultFont,"iv_get_default_font");
        sym(OpenFont,"OpenFont");
        sym(GetFont,"GetFont");
        sym(SetFont,"SetFont");
        sym(CloseFont,"CloseFont");
        sym(DrawTextRect,"DrawTextRect");
        sym(GetGestureFlags, "iv_global_gesture_get_current_flags");
        sym(SetPanelType,"SetPanelType");
        sym(OpenKeyboard,"OpenKeyboard");
        sym(OpenScreen, "OpenScreen");
        sym(CloseApp, "CloseApp");
        sym(ScreenWidth, "ScreenWidth");
        sym(ScreenHeight, "ScreenHeight");
        sym(GetOrientation, "GetOrientation");
        sym(SetOrientation, "SetOrientation");
        sym(GetCurrentTask, "GetCurrentTask");
        sym(GetTaskFramebuffer, "GetTaskFramebuffer");
        sym(ReleaseTaskFramebuffer, "ReleaseTaskFramebuffer");

        sym(PartialUpdateHandwrite, "PartialUpdateHandwrite");
        sym(DynamicUpdateA2, "DynamicUpdateA2");
        sym(DynamicUpdateBW, "DynamicUpdateBW");
        sym(DynamicUpdate, "DynamicUpdate");
        sym(PartialUpdate, "PartialUpdate");
        sym(FullUpdate, "FullUpdate");
        sym(UpdateEx, "UpdateEx");
        sym(ExitUpdateA2, "ExitUpdateA2");
        sym(IsInA2Update, "IsInA2Update");
        sym(IsUpdateInProcess, "IsUpdateInProcess");

        sym(PendingHwEventsCount, "PendingHwEventsCount");
        sym(GetTouchInfoI, "GetTouchInfoI");
        sym(GetTouchContainerLength, "GetTouchContainerLength");
        sym(GetTouchSection, "GetTouchSection");

        sym(SetHardTimer, "SetHardTimer");
        sym(SetWeakTimer, "SetWeakTimer");
        sym(TouchScreenEnable, "TouchScreenEnable");

        capabilities.touchSections = GetTouchContainerLength != nullptr && GetTouchSection != nullptr;
        capabilities.multiTouch = GetTouchContainerLength != nullptr ||
                                  GetTouchInfoI != nullptr;
        capabilities.singlePointerFallback = GetTouchInfoI != nullptr ||
                                            (GetTouchContainerLength != nullptr &&
                                             GetTouchSection != nullptr);
        capabilities.pressure = GetTouchContainerLength != nullptr ||
                                GetTouchInfoI != nullptr;
        capabilities.tilt = capabilities.pressure;
        capabilities.hardwareTimestampField = capabilities.pressure;
        capabilities.handwriteUpdate = PartialUpdateHandwrite != nullptr ||
                                       UpdateEx != nullptr ||
                                       DynamicUpdateA2 != nullptr ||
                                       DynamicUpdateBW != nullptr ||
                                       DynamicUpdate != nullptr ||
                                       PartialUpdate != nullptr;
        capabilities.edgeGestureApi = GetGestureFlags != nullptr;
        capabilities.keyboardApi = OpenKeyboard != nullptr;

        return InkViewMain != nullptr && OpenScreen != nullptr;
    }

    void updateHandwrite(int x, int y, int w, int h) const {
        if (w <= 0 || h <= 0) return;
        if (PartialUpdateHandwrite) {
            PartialUpdateHandwrite(x, y, w, h);
        } else if (UpdateEx) {
            UpdateEx(x, y, w, h, kUpdHandwrite);
        } else if (DynamicUpdateA2) {
            DynamicUpdateA2(x, y, w, h);
        } else if (DynamicUpdateBW) {
            DynamicUpdateBW(x, y, w, h);
        } else if (DynamicUpdate) {
            DynamicUpdate(x, y, w, h);
        } else if (PartialUpdate) {
            PartialUpdate(x, y, w, h);
        }
    }

    void updateFast(int x, int y, int w, int h) const {
        if (w <= 0 || h <= 0) return;
        if (UpdateEx && DynamicUpdateA2 && IsInA2Update) {
            // DynamicUpdateA2 is UpdateEx(UPD_NOREFRESH | UPD_WAIT_BEFORE | A2/A2IN) in
            // SDK 6.11. Omit UPD_WAIT_BEFORE and pace previews in ScreenUpdates.
            constexpr int a2 = 4, enterA2 = 6, kUpdNoRefresh = 0x40000;
            UpdateEx(x, y, w, h, kUpdNoRefresh | (inA2() ? a2 : enterA2));
        } else if (DynamicUpdateA2) {
            DynamicUpdateA2(x, y, w, h);
        } else if (DynamicUpdateBW) {
            DynamicUpdateBW(x, y, w, h);
        } else if (DynamicUpdate) {
            DynamicUpdate(x, y, w, h);
        } else if (PartialUpdate) {
            PartialUpdate(x, y, w, h);
        }
    }

    // A non-A2 update also ends InkView's A2 mode, without ExitUpdateA2's full-screen flash.
    void updatePartial(int x, int y, int w, int h) const {
        if (w <= 0 || h <= 0) return;
        if (PartialUpdate) {
            PartialUpdate(x, y, w, h);
        } else if (FullUpdate) {
            FullUpdate();
        }
    }

    void updateFull() const {
        if (FullUpdate) FullUpdate();
        else if (ExitUpdateA2) ExitUpdateA2();
    }

    bool inA2() const { return IsInA2Update && IsInA2Update(); }
};

} // namespace inkcanvas
