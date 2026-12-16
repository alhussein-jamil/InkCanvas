![InkCanvas Banner](docs/images/hero-banner.svg)

# InkCanvas

**InkCanvas** is a native C++20 infinite-canvas handwriting and note-taking application engineered for the **PocketBook InkPad One (PB1030, RK3566, Firmware 6.11+)**.

It writes directly to InkView's task framebuffer and invokes the hardware **`PartialUpdateHandwrite`** waveform for near-instant ink response, with hardware stylus priority, palm rejection, infinite paper templates, math labels, reference images, and offline SVG/PNG export.

---

## Highlights

- **Edge-to-Edge Fullscreen**: Opens directly to your last note with a small floating corner badge that auto-hides while drawing. Tap the badge (or bottom edge) to open the sleek floating dock.
- **Hardware Low-Latency Ink**: Direct 8-bit framebuffer writes + `PartialUpdateHandwrite` / `DynamicUpdateA2` — zero runtime dependencies.
- **Brush Studio**: 5 distinct brushes (*Pen*, pressure-sensitive *Brush*, graphite-textured *Pencil*, *Marker*, *Highlighter*), 3 ink shades, width slider, and a live stroke preview.
- **6 Vector Shapes**: *Line*, *Arrow*, *Rectangle*, *Circle*, *Triangle*, and *Coordinate Axes* with instant live preview and drag-or-tap placement.
- **Zero-Confusion Gestures & Palm Rejection**: Stylus (`TP_DIGITIZER`) always draws with priority; resting palms and 220 ms post-lift touches are auto-rejected. 2-finger drag/pinch pans & zooms, 2-finger tap undoes, 3-finger tap redoes, and 1-finger pans on canvas (optional `Finger draws` toggle in Settings).
- **True Infinite Canvas**: Unbounded world coordinates (`15%–600%` zoom) backed by a spatial hash grid ($O(k)$ viewport queries) and 5 infinite paper templates (*Blank, Dot Grid, Square Grid, Ruled, Isometric*).
- **Fluid Photos, Sticky Notes & Math Labels**: Insert PNG/JPG/BMP images, framed Sticky Notes, or single-line text with math shortcuts (`^2`, `<=`, `->`, `\pi`, `\sqrt`, `\sum`). Drag the body to move or **drag any of the 4 corner handles** to resize proportionally with instant 1-bit wireframe preview.
- **Complete Offline Persistence**: Atomic binary `.inkc` auto-save (`/mnt/ext1/InkCanvas/`) + vector **SVG** and grayscale **PNG** export.

---

## Controls & Gestures

![InkCanvas Gestures](docs/images/gestures.svg)

| Action | Gesture / Control |
|---|---|
| **Show / Hide Dock** | Tap the floating bottom-right corner badge (auto-hides while drawing), bottom edge, or Menu key |
| **Brushes** | Tap **Pen** icon to open Brush Studio (*Pen, Brush, Pencil, Marker, Highlighter*, 3 shades, live preview, width slider) |
| **Erase** | **Erase** popover (*Stroke* or *Brush* mode) or stylus rubber / side button |
| **Shapes** | **Shapes** card (*Line, Arrow, Rect, Circle, Triangle, Axes*) — drag for live preview or tap start + end |
| **Pan & Zoom** | 2-finger drag / pinch, 1-finger pan (when stylus active), or `%` zoom pill (**100%** / **Fit**) |
| **Undo / Redo** | **2-finger tap** = Undo, **3-finger tap** = Redo, dock arrows, or Prev/Next keys |
| **Insert & Arrange** | **+ → Text / Image / Sticky / Select** → drag body to move, **drag any corner** to resize, tap **Done** |

---

## Architecture

![InkCanvas Architecture](docs/images/architecture.svg)

```text
InkCanvas/
├── src/
│   ├── gfx/           # Shared 2D geometry, Camera viewport, Surface8 & E-Ink RefreshRequest
│   ├── input/         # Shared PointerSample & hardware StylusClassifier
│   ├── ui/            # Shared E-Ink UiLayout, UiChrome (floating cards, pills, typography) & art atlas
│   ├── app/           # AppShell, WorkspaceView interface & PlatformHost (multi-workspace ready)
│   ├── notes/         # NotesWorkspace, Canvas, SpatialIndex, Rasterizer, Shapes, Draft, Storage & UI
│   ├── platform/      # Dynamic dlopen("libinkview.so") 6.11 bridge & PocketBook AppShell host
│   └── tests/         # Host unit tests, input benchmark, and ARMhf QEMU mock InkView harness
├── scripts/           # Cross-compile, QEMU-ARM verify, icon generator, and PB1030 deploy
├── assets/            # 8-bit PocketBook BMP icons & Lato license
├── docs/images/       # README graphics & architecture diagrams
└── third_party/       # InkView 6.11 SDK headers (submodule) & stb_image.h
```

---

## Build & Deploy

Requires a C++20 host compiler, `arm-linux-gnueabihf-g++`, `qemu-arm`, and `binutils`.

```sh
# 1. Run host unit tests, cross-compile ARMv7 NEON binary, verify under QEMU-ARM & check ABI
./scripts/build_pb1030.sh

# 2. Deploy launcher, binary, and icons to mounted PocketBook PB1030
./scripts/deploy_pb1030.sh /run/media/$USER/PB1030
```

Run `make bench` to execute the deterministic input benchmark (`pen`, `line`, `circle`, `pan`, `stroke`, `brush`, and `photo` wireframe drag/settle).

---

## Storage & Notes

- Notes are saved automatically after 2 idle seconds, on note switches, and on hide/exit in `/mnt/ext1/InkCanvas/`.
- Copy PNG, JPG, or BMP files to `/mnt/ext1/InkCanvas/Images/` (or `Downloads`, `My pictures`, `Photo`) to insert them from **+ → Image**.
- System top/bottom edge swipes are cleanly disabled while InkCanvas is visible and restored on exit.
- Third-party attributions: `third_party/stb/stb_image.h` (public domain / MIT) and Lato Bold (`assets/Lato-LICENSE.txt`).
