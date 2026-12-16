# InkCanvas for PocketBook InkPad One (PB1030)

InkCanvas opens the last note fullscreen. **Tap the middle of the bottom edge with one finger or the pen** to reveal the toolbar, then tap the notebook icon at the far right. Tap the down arrow to return to edge-to-edge writing. In Finger ink mode a two-finger tap also toggles the toolbar. You can also hold the pen in the lower-left corner for 650 ms.

The toolbar scales with the screen and orientation. On a 1404 × 1872 InkPad One it occupies 83 pixels in portrait or 77 pixels in landscape. The visible icons are smaller than their tap targets. Short note and image lists shrink to fit their contents. Scaling leaves the board, imported content and pen width unchanged.

## Notes and paper

- **Notes → New note** opens a blank infinite canvas and the PocketBook keyboard. Cancel the keyboard to keep the default numbered title.
- **Rename** changes the current note's title. The highlighted row marks the current note. Tap another name to open it. Previous and Next appear when there are more than five notes.
- Tap the gear and select a paper swatch. From left to right these are blank, dots, square grid, ruled paper and isometric dots. The paper moves with the drawing and is saved separately for each note.
- Drag the slider under the gear to preview and set a width from 1 to 12 pixels at 100% zoom, in half-pixel steps. InkCanvas remembers it across notes and launches. Brush pressure varies around this base width.
- The app saves locally after two idle seconds, on note switches, and on hide or exit. Back up the entire `/mnt/ext1/InkCanvas/` directory. The original version 1 `.inkc` files retain stable filenames. Matching `.title` files store names separately.
- **Gear → Export** saves the whole drawing as SVG and the current view as PNG without controls. Exit from the gear menu requires confirmation.

## Text and reference images

Tap **+** between Move and the zoom percentage.

- **Text** opens the PocketBook keyboard. Enter a single line of up to 120 characters. The built-in font covers printable ASCII, Latin-1, Greek letters and common math symbols. Shortcuts include `^2`, `^3`, `+/-`, `<=`, `>=`, `!=`, `->`, `\pi`, `\theta`, `\sqrt` and `\sum`. For example, `x^2 + y^2 <= 25` displays as **x² + y² ≤ 25**.
- **Image** opens a paged list. Copy PNG, JPEG or BMP files to `InkCanvas/Images` over USB. The picker also checks `InkCanvas`, `Downloads`, `My pictures` and `Photo` on the reader. It scans only those folders, up to 1,000 files, and decodes only the chosen file. Images are converted to grayscale with transparent areas on white.
- Drag the selection, or tap a new location. **−** and **+** resize proportionally. **Done** commits the change and returns to Pen. **Cancel** discards the preview. Use **+ → Select** to move, resize, edit a label or delete an object. Each committed edit is one undo step.
- Ink is always above labels and images. Annotate freely and erase only your handwriting. Labels stay above reference pictures. Tap the zoom percentage and **Fit** to see the whole board.

Ink-only notes retain format version 1. Notes with objects use version 2 and embed the resized image pixels so the source file can be removed. Earlier builds cannot read version 2. Images are limited to 24 MiB input, 16 megapixels and 8,192 pixels per side. The stored longest side is at most 1,792 pixels. Each board supports up to 64 objects and 12 MiB of grayscale object pixels. History shares unchanged bitmaps and discards older actions under memory pressure. The bundled `third_party/stb/stb_image.h` contains the decoder license. No system image libraries or network access are required.

## Drawing

- **Pen** draws a fine, even line. **Brush** varies width with pressure when InkView supplies it.
- **Erase** uses the mode selected under the gear. **Stroke** removes whole strokes. **Brush** cuts only the ink under a 32-pixel round tip and leaves editable pieces. One undo restores an entire eraser drag. The pen eraser or side button can erase when reported by the digitizer.
- **Line** runs from touch-down to lift. **Circle** starts at its center. Drag to see a live outline and lift to finish. For precision, tap once to mark the start or center and tap again to finish. Undo cancels a pending first point. Both tools return to Pen after one shape.
- Use the undo and redo arrows or the previous and next keys. One action reverses one drawing operation.

## Input and palm rejection

Tap the bottom center to show the toolbar, then tap **Gear → Input**. Your choice persists across notes and restarts. The bottom-center shortcut and Settings accept finger taps even in Pen only mode.

- **Gestures** is the default after pen detection. Draw with the pen, use a finger on controls, and pan or pinch with two fingers. Two-finger taps on the board do nothing. Start with fingers about a finger-width apart and move both to zoom. Close contacts and brief one-sided jumps are filtered to reduce unintended pinches.
- **Pen only** blocks finger navigation and drawing. The Settings shortcut stays available so you can switch modes without the pen.
- **Finger ink** allows gestures and single-finger drawing. A palm touching the canvas alone may draw. Readers without a detected pen retain touch access.

The digitizer has priority in every mode. A hand that remains after the pen lifts is ignored until fully lifted. New touches within 180 ms of pen lift are also ignored until released.

## Moving around

In any mode, select **Move** and drag with the pen to pan. Tap the percentage for zoom controls from 15% to 600%. **100%** resets magnification and **Fit** centers the drawing. Select Pen to resume writing.

With touch enabled, drag two fingers in the middle to pan or pinch to zoom. Swipe two fingers horizontally in the top or bottom 400 pixels (portrait) for left to undo and right to redo. You can also swipe one finger across the toolbar. In Gestures mode a single finger can swipe either band on the canvas too, except in Move mode.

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


### Replaying input performance

Run `make bench` to replay pen, line, circle, pan, whole-stroke erase and brush erase against the same 1,808-stroke drawing at 1404 × 1872. Each drag has 300 samples with five samples per display event. Compare repeated runs on the same host. The benchmark reports elapsed microseconds for rendering, dragging, lifting and saving, plus update counts and requested pixels. It excludes framebuffer transfer and physical E Ink refresh time.

Both erasers send the first contact immediately through the handwriting update path. During rapid movement they group samples into batches at least 12 ms apart and flush remaining cuts on lift. Each batch queries the spatial index once, merges overlapping cuts on each segment and redraws only the affected area. The whole drag remains one undo action.
