<div align="center">
  <img src="docs/images/hero-banner.svg" alt="InkCanvas">

  # InkCanvas

  [![CI](https://github.com/alhussein-jamil/InkCanvas/actions/workflows/ci.yml/badge.svg)](https://github.com/alhussein-jamil/InkCanvas/actions/workflows/ci.yml)
  [![Release](https://img.shields.io/github/v/release/alhussein-jamil/InkCanvas?color=141414)](https://github.com/alhussein-jamil/InkCanvas/releases/latest)
  [![License: MIT](https://img.shields.io/badge/License-MIT-2E7D32)](LICENSE)
  ![C++20](https://img.shields.io/badge/C%2B%2B-20-00599C?logo=cplusplus&logoColor=white)
  ![Platform](https://img.shields.io/badge/PocketBook-InkPad%20One%20(PB1030)-333333)

  **InkCanvas is a C++20 handwriting and annotation app for PocketBook InkPad One (PB1030).**

  **[Highlights](#highlights)** · **[Install](#install)** · **[Using InkCanvas](#using-inkcanvas)** · **[Performance](#performance)** · **[Reliability](#reliability-and-data-safety)** · **[Architecture](#architecture)** · **[Development](#development)**

  <p>
    <img src="docs/images/brushes.png" width="32%" alt="Brush palette, sample strokes and shapes">
    <img src="docs/images/notes.png" width="32%" alt="Notes grid and drawing toolbar">
  </p>

  *The test suite renders these previews from the app framebuffer.*
</div>

## Highlights

- The app prioritizes the first pen contact and submits it before processing the rest of the input ([details](#performance)).
- Pan the infinite canvas with two fingers and pinch to zoom from 15% to 600%. A mini-map shows your position and zoom percentage while you move around. Jump back to 100% or fit everything on screen.
- Pick from five brushes (pen, pressure brush, graphite pencil, chisel marker and highlighter) and six shades. Adjust the width and see the stroke change in the preview. Repeated strokes keep the same shade.
- Draw lines, arrows, rectangles, circles, triangles or coordinate axes. To snap a freehand stroke to a shape, hold the stylus still for 350 ms at the end.
- Erase with the brush or remove whole strokes. The stylus eraser end and side button work too. Lasso ink, text and images to move, resize, duplicate or delete them together. Every edit can be undone or redone.
- Add text with math shortcuts such as `^2`, `<=`, `->`, `\pi`, `\sqrt`, `\sum`, or insert a PNG, JPG or BMP. Move, resize, edit or remove items later.
- Choose blank, dotted, square-grid, ruled or isometric paper.
- Open or rename notes from the thumbnail grid. It takes one tap to make a note and two to delete one.
- Export PDF or SVG, or save the current view as a grayscale PNG. PDF and SVG keep strokes as vectors.
- Rest your hand on the screen while you write. The stylus takes priority, and the app ignores touches for a short time after you lift it.

## Install

### From a release (recommended)

1. Download `InkCanvas-<version>-pb1030.tar.gz` and its `.sha256` file from [Releases](https://github.com/alhussein-jamil/InkCanvas/releases/latest). Verify the download with `sha256sum -c InkCanvas-<version>-pb1030.sha256`.
2. Connect the reader over USB and extract the archive at the root of its storage. It contains only `applications/InkCanvas.app`, `applications/inkcanvas/` and `applications/icons/`.
3. Eject the reader safely. InkCanvas appears under **Applications**.

Use the same archive on any PB1030.

### From source, with a home-screen tile

With the reader mounted (for example at `/run/media/$USER/PB1030`):

```sh
./scripts/build_pb1030.sh
./scripts/deploy_pb1030.sh /run/media/$USER/PB1030
```

The deploy script checks each file after copying it, then adds a home-screen tile in `system/config/desktop/view.json`. It backs up the original as `view.json.before-inkcanvas`, leaves the other entries alone and stops if an existing entry conflicts. If the tile disappears after a reset, open **InkCanvas Rescue** from **Applications**.

### Uninstall

Delete `applications/InkCanvas.app`, `applications/InkCanvas Rescue.app`, `applications/inkcanvas/` and `applications/icons/desktop_app_inkcanvas*.bmp`. If you used the deploy script, restore `view.json.before-inkcanvas` or remove the `U_InkCanvas` entry. Leave `InkCanvas/` alone to keep your notes.

### Compatibility

| | |
|---|---|
| Tested device | PocketBook InkPad One (PB1030), firmware 6.11 |
| Binary | ARMv7 hard-float with NEON, C++ runtime linked statically |
| System dependencies | `libinkview.so`, loaded at run time; glibc (the build reports the highest version it needs) |

Other PocketBook models are not compatibility claims. InkCanvas probes InkView functions at startup and falls back when optional APIs are absent. Supported features depend on the result of that probe and on real-device measurement. Use the [real-device matrix and runbook](docs/real-device-verification.md) before reporting a model as compatible.

## Using InkCanvas

![Gestures](docs/images/gestures.svg)

| Action | How |
|---|---|
| Show or hide the toolbar | Tap the tool button on the screen edge, or press the menu key. Drawing hides it again. The toolbar opens as a column on the same edge as the tool button, and its arrow points back to the button. |
| Move the tool button | Hold it for a third of a second until it turns dark, drag it, and let go. It snaps to the nearer side edge and keeps its place. |
| Find out what an icon does | Hold it for half a second. |
| Go back to the canvas | Tap with a finger outside an open panel to close it; tap outside again to hide the toolbar. |
| Brush, shade, width | **Pen** icon. |
| Erase | **Eraser** icon (stroke or brush mode), the stylus eraser end, or the side button. **Clear** asks for a second tap. |
| Shapes | **Shapes** icon, or hold the stylus still for 350 ms at the end of a stroke. |
| Select | **Select** icon: tap text or an image to edit it, or draw a loop around ink, text or images. Drag inside the selection to move it or drag a corner to resize it proportionally. The outline follows your drag; the page updates on lift. |
| Insert | Tap **+**, then Text or Image. Put images in `InkCanvas/Images/`. The app also looks in `Downloads`, `My pictures` and `Photo`. |
| Pan and zoom | Two-finger drag or pinch, even with a lasso selection active, or use the zoom pill (**100%** / **Fit**). Pan stops at the note's coordinate limits. Use **Fit** to find your drawings again. |
| Undo / redo | Tap with two fingers to undo or three to redo. Land and lift together. The toolbar arrows and hardware page keys also work. |
| Notes | Use **Menu** to open, create, rename, delete and export notes. |
| Pages and layers | Open **Settings**, then **Pages and layers**. Use the arrows to switch pages or layers. Hide or lock the current layer to protect it while drawing on another. |
| Import | Open **+** and the file picker. An `.inkc` file adds a page. An `.indb` file opens as a new notebook. A PDF attaches as a reference without importing its layout. |
| Finger drawing | Off by default once a stylus has been used; turn it on in the toolbar. |

Swipe from the top edge for notifications or from the bottom edge to go home at any time. The reader recognizes these swipes before InkCanvas sees the touch, but it ignores them while the panel is in fast (A2) mode. InkCanvas therefore uses A2 only while a finger or pen is on the screen and leaves it with a normal update as soon as the contact lifts. The toolbar, panels and tool button also stay clear of the top and bottom edges, and a touch that starts in the outer edge strip is left to the reader.

## Performance

InkCanvas keeps app-side pen-down timings in memory and reports a summary on hide or exit. The log separates `PartialUpdateHandwrite`/fallback submission cost from panel-visible latency; it does not claim that the panel has updated. A PB1030 result is meaningful only after the external camera procedure in [pen-down verification](docs/pen-down-verification.md) is run and the handwrite update path is recorded.

- **First contact.** InkCanvas submits the first pen sample before processing the rest of the batch. On the PB1030’s 8-bit framebuffer, all freehand brushes use `PartialUpdateHandwrite`. The tool button hides as soon as the pen lands, but its erase goes out as a second update right after the first ink update. A grayscale repaint follows when the pen lifts.
- **Drawing.** New strokes on an unobstructed top layer go directly onto the canvas. When a brush needs to replace its initial dot, InkCanvas redraws that area. When another layer or tool overlaps it, InkCanvas redraws the affected region in order. Gray motion updates can share an 8 ms interval. Pen-down and lift bypass this delay.
- **Gray preview.** While writing, the reader displays gray ink as a fixed pattern of black dots. Retracing a line only sends a handwriting update if the pattern changes. After 180 ms of inactivity, the next timer tick refreshes the affected area, including solid black ink. This restores strokes even when the panel missed a handwriting update. The canvas, saved notes and exports retain full grayscale throughout. Readers without an 8-bit framebuffer or idle timer use grayscale updates directly.
- **Variable-width brushes.** Fountain, pencil and highlighter strokes use bounded rasterization (4096 input samples and 4096 emitted segments per stroke). Dense page and highlighter cases run in `make bench`.
- **Redraws.** For long strokes the renderer keeps a bounded set of samples, prioritizing reversals over straight runs. The note retains all recorded points.
- **Tool button drag.** The button is black and white, so it moves with the same `Handwrite` (DU) updates as ink, at most once every 40 ms at the latest finger position. Dropping it repaints the trail in grayscale.
- **Lasso.** While you drag, only an outline moves over a cached copy of the page. The selection is redrawn once, on lift.
- **Refresh.** On 8-bit screens, InkCanvas compares large redraws with the task framebuffer and skips unchanged regions. Returning from another app restores the page in grayscale. Use **Refresh** for a full clearing pass.
- **Panning.** On sparse pages only the marks and map need repainting. The grid stays still during a drag and returns to its canvas position on lift. Dense pages shift the existing image and redraw newly exposed strips. Pinch previews simplify short runs of points and restore the original detail on lift. When input events queue up, InkCanvas prioritizes the latest position over intermediate previews. When you lift, a grayscale redraw shows the final position. A spatial index finds the strokes in the exposed strip, even on large notes.
- **Saving.** After 2 s of inactivity, the UI captures page snapshots. A background worker writes the complete notebook, the active-page copy and the thumbnail in that order.

`make bench` replays drawing, shapes, panning and erasing on a page with about 1,800 strokes. Use the host timings to catch regressions, not to estimate device speed.

## Reliability and data safety

- **Atomic saves.** InkCanvas writes notes, thumbnails, titles and settings to temporary files. It flushes each file with `fsync`, renames it over the original, then syncs the directory. A crash or power loss leaves either the old file or the new one, never a partial write.
- **Save retries.** If a background save fails, for example when storage is full, InkCanvas warns you, keeps the edits marked as unsaved and retries.
- **Unreadable notes.** The loader checks bounds and limits the stroke count, points per stroke, item size and image dimensions. It rejects corrupt or hostile files and opens a new note without overwriting the unreadable one.
- **Deletion.** Before deleting the open note, InkCanvas finishes any pending save. It then opens another readable note or creates one if none can be read.
- **Storage errors.** The build uses `-fno-exceptions`. File-system calls return error codes, so unexpected storage errors can't abort the app by throwing.
- **Bounded logs.** The launcher keeps `InkCanvas/launch.log` under 256 KB.

### Where data lives

InkCanvas keeps its data in `InkCanvas/` on the reader (`/mnt/ext1/InkCanvas`):

| File | Contents |
|---|---|
| `<note>.inkc` | Strokes, items and view. `INKC` v5 stores stroke geometry and original drawing order. Versions 1–4 remain readable. Version 4 uses stroke IDs for drawing order. |
| `<note>.indb` | Complete notebook with pages, layers and PDF annotation links. InkCanvas opens this file whenever present and uses the `.inkc` copy only for standalone notes. |
| `<note>.thumb`, `<note>.title` | Grid thumbnail and title |
| `<note>.pdf`, `.svg`, `.png` | Exports |
| `last-board`, `ink-width`, `finger-draws`, `brush-eraser`, `digitizer` | Settings |
| `Images/` | Images available to insert |
| `launch.log` | Launcher and diagnostic output |

## Architecture

![Architecture](docs/images/architecture.svg)

Rendering, input and platform code are separate from notes, so another workspace can reuse them.

```text
src/
├── gfx/        Geometry, camera, 8-bit surface with NEON blits, refresh requests
├── input/      Pointer samples and stylus/finger classification
├── ui/         E Ink UI layout, chrome and the icon atlas
├── app/        AppShell, WorkspaceView interface and PlatformHost callbacks
├── notes/      Notes workspace: canvas, spatial index, rasterizer, shapes, items, storage, UI
├── platform/   InkView bridge (dlopen of libinkview.so) and the PocketBook event loop
└── tests/      Host tests, benchmark and a mock InkView for the ARM emulator test
```

- **`platform/`** is the only layer that talks to InkView. It turns events into pointer frames, copies changed rectangles to the task framebuffer and picks the waveform for each refresh. It loads InkView with `dlopen`, so the binary links only to the system C and math libraries.
- **`app/`** defines `WorkspaceView`: input in, refresh requests out. The notes workspace is one implementation; a reader or annotation workspace could be another.
- **`notes/`** contains the note logic. It doesn't need InkView, so the whole layer can be tested on the host.

## Development

Requirements on Debian or Ubuntu:

```sh
sudo apt-get install g++ g++-arm-linux-gnueabihf binutils-arm-linux-gnueabihf qemu-user file python3
```

| Command | What it does |
|---|---|
| `make test` | Host tests: rendering, input, gestures, storage, corrupt-file handling, workspace flows |
| `make qemu-test` | Builds the ARM binary and runs it under QEMU against a mock InkView (drawing, palm, gestures, autosave) |
| `python3 src/tests/test_launcher.py` | Checks deployment and home-screen registration in a temporary directory |
| `make bench` | Deterministic host benchmark |
| `make icons` | Regenerates the icon atlas and launcher icons; requires `python3-cairosvg`, `python3-pil`, and `fonts-lato` |
| `./scripts/build_pb1030.sh` | Host tests, ARM build and QEMU test, launcher and icon checks, and an ABI report |
| `make dist` | Reproducible release archive and checksum in `build/dist/` |

Every push runs the same checks in [CI](.github/workflows/ci.yml). Push a `v*` tag to run the checks again and publish the archive via the [release workflow](.github/workflows/release.yml). InkCanvas writes its build version to `launch.log` on startup.

Before a release, run the [pen-down camera procedure](docs/pen-down-verification.md) and the [real-device matrix](docs/real-device-verification.md). The emulator cannot verify panel-visible latency, stylus feel or firmware behavior.

Issues and pull requests are welcome. Run `./scripts/build_pb1030.sh` before submitting.

## License

InkCanvas is under the MIT license ([LICENSE](LICENSE)). It bundles [`stb_image.h`](third_party/stb/stb_image.h) (public domain / MIT) and the Lato font ([license](assets/Lato-LICENSE.txt)). The InkView headers in `third_party/pocketbook-inkview` are a reference-only submodule.
