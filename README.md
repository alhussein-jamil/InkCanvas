![InkCanvas Banner](docs/images/hero-banner.svg)

# InkCanvas

[![CI](https://github.com/alhussein-jamil/InkCanvas/actions/workflows/ci.yml/badge.svg)](https://github.com/alhussein-jamil/InkCanvas/actions/workflows/ci.yml)
[![Release](https://img.shields.io/github/v/release/alhussein-jamil/InkCanvas?color=141414)](https://github.com/alhussein-jamil/InkCanvas/releases/latest)
[![License: MIT](https://img.shields.io/badge/License-MIT-2E7D32)](LICENSE)
![C++20](https://img.shields.io/badge/C%2B%2B-20-00599C?logo=cplusplus&logoColor=white)
![Target](https://img.shields.io/badge/Target-ARMv7%20NEON%20(Cortex--A55)-141414)
![Platform](https://img.shields.io/badge/PocketBook-PB1030%20%7C%20InkView%206.11%2B-333333)
![Dependencies](https://img.shields.io/badge/Runtime%20Deps-Zero-2E7D32)

**InkCanvas** is a native C++20 infinite-canvas handwriting and note-taking application engineered for the **PocketBook InkPad One (PB1030, Rockchip RK3566, Firmware 6.11+)**.

It writes directly to InkView's task framebuffer and invokes hardware **`PartialUpdateHandwrite`** / **`DynamicUpdateA2`** waveforms for near-instant E-Ink response, followed by a grayscale partial refresh when idle. It features NEON-accelerated rasterization, live Bézier smoothing, hold-to-snap shapes, Lasso selection, fitted-area thumbnail notes, and offline **PDF / SVG / PNG** export.

---

## Highlights

- **Edge-to-Edge Fullscreen**: Opens directly to your last note with a small auto-hiding active-tool corner badge. Touching the canvas while any tool popover is open hides the menu and starts drawing immediately.
- **Hardware Low-Latency Ink**: Direct 8-bit framebuffer blits + `PartialUpdateHandwrite` / `DynamicUpdateA2`, ARM NEON `vminq_u8` darken spans, midpoint quadratic Bézier smoothing, and Cortex-A55 LTO codegen — zero runtime dependencies.
- **Visual Brush Studio**: 5 distinct brushes (*Pen*, *Pressure Brush*, *Graphite Pencil*, *Chisel Marker*, *Highlighter*), 6 circular grayscale shade swatches, live S-curve preview, and width slider.
- **6 Vector Shapes + Hold-to-Snap**: Dedicated *Line*, *Arrow*, *Rectangle*, *Circle*, *Triangle*, and *Coordinate Axes* tools — plus pause the stylus `350 ms` at the end of a freehand stroke to auto-snap crisp lines, circles, triangles, and rectangles.
- **Zero-Confusion Palm Rejection & Gestures**: Stylus (`TP_DIGITIZER`) always draws with priority; resting hands and `220 ms` post-lift touches are ignored. **2-finger drag / pinch** pans & zooms with a transient mini-map, **2-finger tap** undoes, **3-finger tap** redoes, and PocketBook system top/bottom finger swipes remain usable whenever not actively drawing.
- **Smart Select & Lasso**: Tap any placed text or image to move, resize via 4 corner handles (1-bit wireframe preview), edit, or delete — or drag a loop to lasso strokes to move, duplicate, or delete.
- **Visual Thumbnail Notes Grid**: 3×2 grid of fitted-area `180×240` page previews, instant 1-tap `+ New` note creation, inline rename, and safe 2-tap delete.
- **Async Offline Persistence & Export**: Coalescing background `.inkc` + `.thumb` auto-save (`/mnt/ext1/InkCanvas/`) + zero-dependency vector **PDF 1.4**, **SVG**, and grayscale **PNG** export.

---

## Controls & Gestures

![InkCanvas Gestures](docs/images/gestures.svg)

| Action | Gesture / Control |
|---|---|
| **Show / Hide Dock** | Tap the auto-hiding bottom-right active-tool badge (or Menu key); start drawing to auto-hide |
| **Icon Tooltips** | Press and hold any icon (`450 ms`) to preview its description in the top bubble |
| **Brushes & Shades** | **Pen** icon → 5 brushes, 6 grayscale swatches, live S-curve preview, width slider |
| **Erase & Clear Canvas** | **Eraser** popover (*Stroke* / *Brush* / safe 2-tap `⊘ Clear`) or stylus rubber / side button |
| **Shapes** | **Shapes** pill (*Line, Arrow, Rect, Circle, Triangle, Axes*) or hold stylus `350 ms` to snap |
| **Select / Lasso** | **Select** dock icon → tap text/image to move, resize, edit, or delete; drag loop to lasso strokes |
| **Insert** | **+** → Text (with math shortcuts `^2`, `<=`, `->`, `\pi`, `\sqrt`, `\sum`) or Image |
| **Pan & Zoom** | **2-finger drag / pinch** (`15%–600%`) with transient mini-map, or `%` pill (**100%** / **Fit**) |
| **Undo / Redo** | **2-finger tap** = Undo, **3-finger tap** = Redo, dock arrows, or Prev/Next hardware keys |

---

## Architecture

![InkCanvas Architecture](docs/images/architecture.svg)

InkCanvas is structured around a workspace-agnostic `AppShell` + `WorkspaceView` + `PlatformHost` boundary so future workspaces (such as an integrated document reader) can share `gfx/`, `input/`, `ui/`, and `platform/` without coupling to `notes/`.

```text
InkCanvas/
├── .github/workflows/ci.yml   # Automated host test, ARMhf cross-build, QEMU-ARM & ABI CI
├── src/
│   ├── gfx/                   # Shared 2D geometry, Camera viewport, Surface8 (NEON) & RefreshRequest
│   ├── input/                 # Shared PointerSample & hardware StylusClassifier
│   ├── ui/                    # Shared E-Ink UiLayout, UiChrome (floating cards, bubbles) & art atlas
│   ├── app/                   # AppShell, WorkspaceView interface & PlatformHost
│   ├── notes/                 # NotesWorkspace, Canvas, SpatialIndex, Rasterizer, Shapes, Draft, Storage & UI
│   ├── platform/              # Dynamic dlopen("libinkview.so") 6.11 bridge, EdgeGestureGuard & PocketBook host
│   └── tests/                 # Host unit/stress tests, deterministic benchmark & ARMhf QEMU mock InkView
├── scripts/                   # Cross-compile, QEMU-ARM verify, icon generator & PB1030 deploy
├── assets/                    # 8-bit PocketBook BMP icons & Lato license
├── docs/images/               # README graphics & architecture diagrams
└── third_party/               # InkView 6.11 SDK headers (submodule) & stb_image.h
```

---

## Build & Deploy

Requires a C++20 host compiler, `arm-linux-gnueabihf-g++`, `qemu-arm`, `binutils`, and `python3`.

```sh
# 1. Run host tests, Cortex-A55 LTO ARMv7 build, QEMU-ARM verification & ELF/GLIBC ABI audit
./scripts/build_pb1030.sh

# 2. Deploy launcher, binary, and icons to mounted PocketBook PB1030
./scripts/deploy_pb1030.sh /run/media/$USER/PB1030
```

Run `make bench` to execute the deterministic input benchmark (`pen`, `line`, `circle`, `pan`, `stroke`, `brush`, and `photo` wireframe drag/settle).

---

## Storage & Notes

- Notes and fitted-area thumbnails auto-save asynchronously after 2 idle seconds (and flush synchronously on note switch, hide, or exit) in `/mnt/ext1/InkCanvas/`.
- Copy PNG, JPG, or BMP files to `/mnt/ext1/InkCanvas/Images/` (or `Downloads`, `My pictures`, `Photo`) to insert them from **+ → Image**.
- PocketBook system top/bottom edge swipes are dynamically blocked only while actively drawing (stylus down/debounce or *Finger draw* ON) and restored whenever idle or on exit.
- Third-party attributions: `third_party/stb/stb_image.h` (public domain / MIT) and Lato Bold (`assets/Lato-LICENSE.txt`).
