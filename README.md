![InkCanvas Banner](docs/images/hero-banner.svg)

# InkCanvas

**InkCanvas** is a native C++20 infinite-canvas handwriting and note-taking application engineered for the **PocketBook InkPad One (PB1030, RK3566, Firmware 6.11+)**.

It writes directly to InkView's task framebuffer and invokes the hardware **`PartialUpdateHandwrite`** waveform for near-instant ink response, with hardware stylus priority, palm rejection, infinite paper templates, math labels, reference images, and offline SVG/PNG export.

---

## Highlights

- **Edge-to-Edge Fullscreen**: Opens directly to your last note. Tap the **bottom center edge** to toggle the adaptive toolbar.
- **Hardware Low-Latency Ink**: Direct 8-bit framebuffer writes + `PartialUpdateHandwrite` / `DynamicUpdateA2` — zero runtime dependencies.
- **Reliable Palm Rejection**: Prioritizes `TP_DIGITIZER` stylus input, filters lingering palms with a 180 ms post-lift debounce, and supports **Gestures**, **Pen only**, and **Finger ink** modes.
- **True Infinite Canvas**: Unbounded world coordinates (`15%–600%` zoom) backed by a spatial hash grid ($O(k)$ viewport queries) and 5 infinite paper templates (*Blank, Dot Grid, Square Grid, Ruled, Isometric*).
- **Fluid Photos & Math Labels**: Insert PNG/JPG/BMP images or single-line text with math shortcuts (`^2`, `<=`, `->`, `\pi`, `\sqrt`, `\sum`). Drag the body to move or **drag any of the 4 corner handles** to resize proportionally with instant 1-bit wireframe preview.
- **Complete Offline Persistence**: Atomic binary `.inkc` auto-save (`/mnt/ext1/InkCanvas/`) + vector **SVG** and grayscale **PNG** export.

---

## Controls & Gestures

![InkCanvas Gestures](docs/images/gestures.svg)

| Action | Gesture / Control |
|---|---|
| **Toggle Toolbar** | Tap bottom center edge (or hold pen 650 ms in bottom-left corner, or Menu key) |
| **Draw / Pressure Brush** | Stylus drag (**Pen** = uniform, **Brush** = pressure-sensitive) |
| **Erase** | **Erase** tool (*Stroke* or *Brush* mode under Gear) or stylus rubber / side button |
| **Line / Circle** | Drag for live outline, or tap start + tap end for precision |
| **Pan & Zoom** | 2-finger drag / pinch, or **Move** tool + `%` menu (**100%** / **Fit**) |
| **Undo / Redo** | Swipe left/right in top or bottom band, toolbar arrows, or Prev/Next keys |
| **Move / Resize Photo or Label** | **+ → Image / Text / Select** → drag body to move, **drag any corner** to resize, tap **Done** |

---

## Architecture

![InkCanvas Architecture](docs/images/architecture.svg)

```text
InkCanvas/
├── src/
│   ├── core/          # Canvas, SpatialIndex, WristGuard, DraftController, Rasterizer, Storage, UI
│   ├── platform/      # Dynamic dlopen("libinkview.so") 6.11 bridge & PB1030 event loop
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
