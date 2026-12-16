# InkCanvas for PocketBook InkPad One (PB1030)

InkCanvas opens fullscreen. Write right to the edges. Tap with two fingers to show or hide tools. Holding the pen still for 650 ms in the upper-left 100 × 100 pixels also reveals them. A short stroke there still draws. It returns to the last board and saves locally after two idle seconds, when switching boards, and on hide or exit. The first-use tip disappears after drawing. Bring it back with **Menu → Quick guide**.

## Drawing

- **Pen** draws a fine, even line. **Brush** varies width with pressure when InkView supplies it.
- **Erase** removes whole strokes. One undo restores an entire eraser drag. The pen eraser or side button can erase when reported by the digitizer.
- **Line** runs from touch-down to lift. **Circle** starts at its center. Drag to preview the radius. Both tools return to Pen after one shape.
- Use **Undo** and **Redo** or the previous and next keys where available.

## Moving around

Drag two fingers to pan. Pinch around the point you want to keep in view. **Move** lets you drag with the pen or one finger. Select Pen to resume drawing. The percentage opens zoom controls from 15% to 600%. Tap 100% inside those controls to reset magnification. **Fit** centers the drawing within the zoom limits.

The digitizer takes priority over fingers. After a hardware pen is detected, a single finger can operate controls without leaving ink. Explicit digitizer detection is remembered on subsequent launches. Before detection, touch drawing is available for firmware that does not distinguish pen input. Contacts still down after pen lift or arriving within 180 ms are ignored until lifted. Single-pointer firmware can use Move and the zoom controls.

## Boards

**Menu** has board switching, blank or dotted paper, screen refresh, full-screen drawing, export and exit. The Menu key also toggles tools where available. Boards live in `/mnt/ext1/InkCanvas/` as version 1 `.inkc` files. Export writes an SVG of the drawing and a PNG of the current view without controls. Back up this folder before moving to another reader.

## Build and installation

Use a C++20 host compiler, ARM hard-float cross compiler, ARM sysroot, QEMU user-mode emulator and binutils.

```sh
./scripts/build_pb1030.sh
./scripts/deploy_pb1030.sh /run/media/$USER/PB1030
```

The build runs host tests, compiles ARMv7 with NEON and tests the binary with a mock InkView library using a 1404 × 1872 display and 1408-byte stride. The deployment script verifies the launcher, binary and launcher icons. Safely eject the reader and open InkCanvas from Applications.

The build uses pre-generated masks and icons. To change the artwork, install Pillow, CairoSVG and the Lato Bold font on the host, run `make icons`, then rebuild. Font license in `assets/Lato-LICENSE.txt`.

## Display path

InkCanvas draws new segments directly into an 8-bit surface, copies the changed rectangle to the task framebuffer and requests the InkView handwriting waveform. It retains one framebuffer attachment while visible and reacquires it after display changes. Navigation batches camera updates per InkView event. Fullscreen pans on dense boards reuse overlapping pixels and render newly exposed strips. Lifting the fingers restores an exact render. Tests exercise rendering and event handling. Physical pen latency, ghosting and launcher presentation require the reader itself.
