![InkCanvas Banner](docs/images/hero-banner.svg)

# InkCanvas

[![CI](https://github.com/alhussein-jamil/InkCanvas/actions/workflows/ci.yml/badge.svg)](https://github.com/alhussein-jamil/InkCanvas/actions/workflows/ci.yml)
[![Release](https://img.shields.io/github/v/release/alhussein-jamil/InkCanvas?color=141414)](https://github.com/alhussein-jamil/InkCanvas/releases/latest)
[![License: MIT](https://img.shields.io/badge/License-MIT-2E7D32)](LICENSE)
![C++20](https://img.shields.io/badge/C%2B%2B-20-00599C?logo=cplusplus&logoColor=white)
![Target](https://img.shields.io/badge/Target-ARMv7%20NEON%20(Cortex--A55)-141414)
![Platform](https://img.shields.io/badge/PocketBook-PB1030%20%7C%20InkView%206.11%2B-333333)
![Offline](https://img.shields.io/badge/Works-Offline-2E7D32)

**InkCanvas** is an offline handwriting and note-taking app for the **PocketBook InkPad One (PB1030)**. Write and sketch on a zoomable canvas, organize notes, and export your work.

Built in C++20 for InkView, it uses the task framebuffer and E Ink update waveforms for interactive drawing. It targets firmware 6.11+; compatibility with other devices and firmware versions is not established.

**[Features](#highlights)** · **[Controls](#controls--gestures)** · **[Build and deploy](#build--deploy)** · **[Testing](#testing)** · **[Architecture](#architecture)** · **[Storage](#storage--notes)**

## In action

<p>
  <img src="docs/images/brushes.png" width="32%" alt="InkCanvas brush palette, sample strokes, and shapes">
  <img src="docs/images/notes.png" width="32%" alt="InkCanvas notes grid and drawing toolbar">
</p>

These are application-rendered previews from the host test suite, not photographs or on-device latency measurements. Freehand ink submits the first pen contact to InkView without waiting for pen motion or for buffered samples to finish processing.

## Highlights

- **Edge-to-Edge Fullscreen**: Opens directly to your last note with a small auto-hiding active-tool corner badge. Touching the canvas while any tool popover is open hides the menu and starts drawing immediately.
- **E Ink Drawing**: Direct 8-bit framebuffer blits, `PartialUpdateHandwrite` / `DynamicUpdateA2`, ARM NEON rasterization, and midpoint quadratic Bézier smoothing.
- **Visual Brush Studio**: 5 distinct brushes (*Pen*, *Pressure Brush*, *Graphite Pencil*, *Chisel Marker*, *Highlighter*), 6 circular grayscale shade swatches, live S-curve preview, and width slider.
- **6 Vector Shapes + Hold-to-Snap**: Dedicated *Line*, *Arrow*, *Rectangle*, *Circle*, *Triangle*, and *Coordinate Axes* tools — plus pause the stylus `350 ms` at the end of a freehand stroke to auto-snap crisp lines, circles, triangles, and rectangles.
- **Palm Rejection & Gestures**: Stylus (`TP_DIGITIZER`) draws with priority; resting hands and `220 ms` post-lift touches are ignored. **2-finger drag / pinch** pans & zooms with a transient mini-map, **2-finger tap** undoes, **3-finger tap** redoes, and PocketBook system top/bottom finger swipes remain usable whenever not actively drawing.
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
| **Undo / Redo** | **2-finger tap** = Undo, **3-finger tap** = Redo, or dock arrows |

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

Clone the repository with its SDK-header submodule:

```sh
git clone --recurse-submodules https://github.com/alhussein-jamil/InkCanvas.git
cd InkCanvas
```

On Debian/Ubuntu, install the host compiler, ARM hard-float cross-toolchain, QEMU, and supporting tools:

```sh
sudo apt-get install g++ g++-arm-linux-gnueabihf binutils-arm-linux-gnueabihf qemu-user file python3
```

Build and run the automated checks:

```sh
./scripts/build_pb1030.sh
```

With the device mounted over USB, deploy the binary, launcher and icons:

```sh
./scripts/deploy_pb1030.sh /run/media/$USER/PB1030
```

Use your actual mount path. Deployment updates the PocketBook launcher configuration and creates an independent **InkCanvas Rescue** launcher. Back up notes and launcher configuration before testing. Eject the device safely before opening InkCanvas.

The binary dynamically loads the device's `libinkview.so` and requires compatible system C libraries. The build script prints its ARM ABI and highest required GLIBC version; it does not prove compatibility with a particular firmware.

## Testing

| Command | Coverage |
|---|---|
| `make test` | Host rendering, input, persistence and workspace regression tests |
| `make qemu-test` | ARM build and simulated InkView events, framebuffer, gestures and auto-save |
| `python3 src/tests/test_launcher.py` | Deployment and launcher registration in a temporary directory; requires an existing build |
| `make bench` | Deterministic host input and rendering timings, not device latency |
| `./scripts/build_pb1030.sh` | Host tests, ARM/QEMU test, launcher test, icon inspection and ABI report |

QEMU uses a mock InkView library. It cannot verify physical stylus behavior, screen waveforms, battery use, real-world latency, or firmware compatibility. Validate these on a device before distribution.

---

## Storage & Notes

- Notes and fitted-area thumbnails auto-save asynchronously after 2 idle seconds and flush on note switch, hide, or exit in `/mnt/ext1/InkCanvas/`. Keep backups of `.inkc` files; a failed note save displays a warning and can be retried.
- Copy PNG, JPG, or BMP files to `/mnt/ext1/InkCanvas/Images/` (or `Downloads`, `My pictures`, `Photo`) to insert them from **+ → Image**.
- PocketBook system top/bottom edge swipes are dynamically blocked only while actively drawing (stylus down/debounce or *Finger draw* ON) and restored whenever idle or on exit.
- Third-party attributions: `third_party/stb/stb_image.h` (public domain / MIT) and Lato Bold (`assets/Lato-LICENSE.txt`).
