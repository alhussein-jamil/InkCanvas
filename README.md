# InkCanvas for PocketBook InkPad One (PB1030)

InkCanvas opens the last note fullscreen. **Tap the middle of the bottom edge** to reveal the toolbar, then tap the notebook icon at the far right. Tap the down arrow to return to edge-to-edge writing. A two-finger tap also toggles the toolbar. You can also hold the pen in the lower-left corner for 650 ms.

## Notes and paper

- **Notes → New note** opens a blank infinite canvas and the PocketBook keyboard. Cancel the keyboard to keep the default numbered title.
- **Rename** changes the current note's title. The highlighted row marks the current note. Tap another name to open it. Previous and Next appear when there are more than five notes.
- Tap the gear and select a paper swatch. From left to right these are blank, dots, square grid, ruled paper and isometric dots. The paper moves with the drawing and is saved separately for each note.
- Drag the slider under the gear to preview and set a width from 1 to 12 pixels at 100% zoom, in half-pixel steps. InkCanvas remembers it across notes and launches. Brush pressure varies around this base width.
- The app saves locally after two idle seconds, on note switches, and on hide or exit. Back up the entire `/mnt/ext1/InkCanvas/` directory. The original version 1 `.inkc` files retain stable filenames. Matching `.title` files store names separately.
- **Gear → Export** saves the whole drawing as SVG and the current view as PNG without controls. Exit from the gear menu requires confirmation.

## Drawing

- **Pen** draws a fine, even line. **Brush** varies width with pressure when InkView supplies it.
- **Erase** uses the mode selected under the gear. **Stroke** removes whole strokes. **Brush** cuts only the ink under a 32-pixel round tip and leaves editable pieces. One undo restores an entire eraser drag. The pen eraser or side button can erase when reported by the digitizer.
- **Line** runs from touch-down to lift. **Circle** starts at its center. Drag to see a live outline and lift to finish. For precision, tap once to mark the start or center and tap again to finish. Undo cancels a pending first point. Both tools return to Pen after one shape.
- Swipe two fingers horizontally in the top or bottom 400 pixels (portrait) for **left to undo, right to redo**. Start in the middle to pan. You can also swipe one finger across the toolbar, tap its arrows or use the previous/next keys. With finger drawing off, a single finger can swipe either band on the canvas too, except in Move mode.

## Moving around

Drag two fingers to pan. Pinch around the point you want to keep in view. **Move** lets you drag with the pen or one finger. Select Pen to resume drawing. The percentage opens zoom controls from 15% to 600%. Tap 100% inside those controls to reset magnification. **Fit** centers the drawing within the zoom limits.

Open the gear and tap **Finger drawing** to turn it on or off. Your choice and eraser mode persist across notes and restarts. With finger drawing on, a palm touching the canvas alone can leave a mark. The digitizer takes priority over fingers. Until you choose a setting, after a hardware pen is detected, a single finger can operate controls without leaving ink. Explicit digitizer detection is remembered on subsequent launches. Before detection, touch drawing is available for firmware that does not distinguish pen input. Contacts still down after pen lift or arriving within 180 ms are ignored until lifted. Single-pointer firmware can use Move and the zoom controls.

## Build and installation

Use a C++20 host compiler, ARM hard-float cross compiler, ARM sysroot, QEMU user-mode emulator and binutils.

```sh
./scripts/build_pb1030.sh
./scripts/deploy_pb1030.sh /run/media/$USER/PB1030
```

The build runs host tests, compiles ARMv7 with NEON and tests the binary with a mock InkView library using a 1404 × 1872 display and 1408-byte stride. The deployment script verifies the launcher, binary and launcher icons. It registers InkCanvas under General using [absolute device paths](https://github.com/jjrrw174/PocketBook-Desktop-and-App-Customizations#changing-the-app-icon) for the launcher and both BMP icons in `system/config/desktop/view.json`. The previous configuration is backed up as `view.json.before-inkcanvas`. The independent **InkCanvas Rescue** entry uses standard application discovery and opens the same notes if the desktop entry fails. Safely eject the reader and open InkCanvas from Applications.

The build uses pre-generated masks and icons. To change the artwork, install Pillow, CairoSVG and the Lato Bold font on the host, run `make icons`, then rebuild. Font license in `assets/Lato-LICENSE.txt`.

## System gestures

The [InkView 6.11 RK SDK](https://download.pocketbook-int.com/TestFW/SDK/SDK-RK-6.11.tar.gz) defines the edge swipes in `inkview/global_gesture.h`. InkCanvas saves the top and bottom edge flags independently, disables both system swipes while visible and restores each original setting on hide or exit. Toolbar actions require a tap and release without sliding. The startup log in `InkCanvas/launch.log` records the flags before and after the change. A second value of 0 means disabled and -1 indicates missing APIs.

## Display path

InkCanvas draws new segments directly into an 8-bit surface, copies the changed rectangle to the task framebuffer and requests the InkView handwriting waveform. It retains one framebuffer attachment while visible and reacquires it after display changes. Navigation batches camera updates per InkView event. Pans reuse overlapping pixels and render newly exposed strips both fullscreen and above the stationary toolbar. Intermediate updates are spaced by at least 35 ms. Undo and redo repaint the changed strokes’ bounds. Diagonal lines limit pixel tests to a narrow strip along the ink. Lifting the fingers restores an exact render. Tests exercise rendering and event handling. Physical pen latency, ghosting and launcher presentation require the reader itself.

Freehand samples go directly to the handwriting path. Shape drags show full outlines spaced 50 to 110 ms apart depending on area. Pen lift commits the last position immediately. Erasing combines damaged bounds per input event. The native keyboard and system font are dynamically resolved from InkView. Without the keyboard API, notes retain numbered titles.
