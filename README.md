![InkCanvas banner](docs/images/hero-banner.svg)

# InkCanvas

[![CI](https://github.com/alhussein-jamil/InkCanvas/actions/workflows/ci.yml/badge.svg)](https://github.com/alhussein-jamil/InkCanvas/actions/workflows/ci.yml)
[![Release](https://img.shields.io/github/v/release/alhussein-jamil/InkCanvas?color=141414)](https://github.com/alhussein-jamil/InkCanvas/releases/latest)
[![License: MIT](https://img.shields.io/badge/License-MIT-2E7D32)](LICENSE)
![C++20](https://img.shields.io/badge/C%2B%2B-20-00599C?logo=cplusplus&logoColor=white)
![Platform](https://img.shields.io/badge/PocketBook-InkPad%20One%20(PB1030)-333333)

InkCanvas is a fast, offline handwriting app for the PocketBook InkPad One (PB1030). Write or sketch with the stylus, zoom out when you need more room, and export your notes as PDF, SVG or PNG. It runs directly on InkView without a network connection, an account or a background service.

If you want to build on it, the C++20 codebase is small and split into layers. You can run the tests on your computer and in an ARM emulator, and reproduce the release packages locally.

**[Highlights](#highlights)** · **[Install](#install)** · **[Using InkCanvas](#using-inkcanvas)** · **[Performance](#performance)** · **[Reliability](#reliability-and-data-safety)** · **[Architecture](#architecture)** · **[Development](#development)** · **[Roadmap](#roadmap-and-collaboration)**

<p>
  <img src="docs/images/brushes.png" width="32%" alt="Brush palette, sample strokes and shapes">
  <img src="docs/images/notes.png" width="32%" alt="Notes grid and drawing toolbar">
</p>

*The test suite renders these previews from the app's framebuffer.*

## Highlights

- The app draws and submits the first pen contact before processing the rest of the input. That takes about 0.1 ms on a PB1030 ([details](#performance)).
- Pan the infinite canvas with two fingers and pinch to zoom from 15% to 600%. A mini-map appears while you move around. Jump back to 100% or fit everything on screen.
- Pick from five brushes (pen, pressure brush, graphite pencil, chisel marker and highlighter) and six shades. Adjust the width and see the stroke change in the preview.
- Draw lines, arrows, rectangles, circles, triangles or coordinate axes. To snap a freehand stroke to a shape, hold the stylus still for 350 ms at the end.
- Erase with the brush or remove whole strokes. The stylus eraser end and side button work too. Lasso strokes to move, resize, duplicate or delete them. Every edit can be undone or redone.
- Add text with math shortcuts such as `^2`, `<=`, `->`, `\pi`, `\sqrt`, `\sum`, or insert a PNG, JPG or BMP. Move, resize, edit or remove items later.
- Choose blank, dotted, square-grid, ruled or isometric paper.
- Open or rename notes from the thumbnail grid. It takes one tap to make a note and two to delete one.
- Export a vector PDF or SVG, or save the current view as a grayscale PNG. No extra libraries are needed for export.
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

Other PocketBook models with InkView 6.11 and a digitizer stylus will likely work, but haven't been tested. InkCanvas looks up InkView functions on startup. If an optional function is missing, it uses a slower screen update instead.

## Using InkCanvas

![Gestures](docs/images/gestures.svg)

| Action | How |
|---|---|
| Show or hide the toolbar | Tap the small badge in the bottom-right corner, or press the menu key. Drawing hides it again. |
| Find out what an icon does | Hold it for half a second. |
| Brush, shade, width | **Pen** icon. |
| Erase | **Eraser** icon (stroke or brush mode), the stylus eraser end, or the side button. **Clear** asks for a second tap. |
| Shapes | **Shapes** icon, or hold the stylus still for 350 ms at the end of a stroke. |
| Select | **Select** icon: tap text or an image to edit it, or draw a loop around strokes. Drag inside the selection to move it or drag a corner to resize it proportionally. The outline follows your drag; the ink updates on lift. |
| Insert | Tap **+**, then Text or Image. Put images in `InkCanvas/Images/`. The app also looks in `Downloads`, `My pictures` and `Photo`. |
| Pan and zoom | Two-finger drag or pinch, or the zoom pill (**100%** / **Fit**). Pan stops at the note's coordinate limits. Use **Fit** to find your drawings again. |
| Undo / redo | Two-finger tap / three-finger tap, the toolbar arrows, or the hardware page keys. |
| Notes | **Menu** icon: open, create, rename, delete and export notes. |
| Finger drawing | Off by default once a stylus has been used; turn it on in the toolbar. |

You can still use the reader's top and bottom edge swipes while writing with the stylus. InkCanvas pauses those gestures during finger drawing, item placement and lasso drags so a gesture near the edge doesn't open a system panel. It restores them when you close the app.

## Performance

On a PB1030, the app took 93 µs on average and 142 µs at most to submit the screen update after receiving pen-down (19 strokes). That measures the app's work, not the time it takes for ink to appear on the panel. InkCanvas keeps the timings in memory and writes a summary to `InkCanvas/launch.log` when it closes.

- **First contact.** InkCanvas draws the first pen sample and submits it with `PartialUpdateHandwrite` before processing the rest of the batch. Toolbar and badge redraws wait until the pen lifts, keeping them out of the first ink update.
- **Drawing.** Each new stylus sample refreshes only the area around it. InkCanvas uses NEON for 8-bit rasterization and smooths strokes with quadratic curves.
- **Redraws.** For constant-width ink, the renderer merges nearly straight runs and fills each row of a segment in one pass.
- **Lasso.** While you drag, only an outline moves over a cached copy of the page. The selection is redrawn once, on lift.
- **Panning.** The app shifts the image already on screen and draws only the newly exposed strip. Refreshes follow the pace of the panel's fast waveform. A spatial index finds the strokes in that strip, even on large notes.
- **Saving.** Autosave starts 2 s after the last input on a lower-priority thread. The UI thread only takes a flat copy of the note in memory.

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
| `<note>.inkc` | Note: strokes, items and view, in a versioned binary format (`INKC`) |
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
| `./scripts/build_pb1030.sh` | Everything above plus an ABI report (architecture, stack flags, highest glibc version) |
| `make dist` | Reproducible release archive and checksum in `build/dist/` |

Every push runs the same checks in [CI](.github/workflows/ci.yml). Push a `v*` tag to run the checks again and publish the archive via the [release workflow](.github/workflows/release.yml). InkCanvas writes its build version to `launch.log` on startup.

Before a release, check stylus feel, display waveforms, battery use and firmware differences on a real device. The emulator can't check those.

## Roadmap and collaboration

InkCanvas is ready for everyday notes. A few things are still worth trying:

- Measure the time from stylus contact to visible ink with a high-speed camera. Waveform selection and the handwriting update path are where help would make the biggest difference.
- Try hardware timestamps, stylus tilt and pen samples outside the multi-touch container to improve stroke accuracy and pressure response.
- Speed up variable-width, pencil and highlighter strokes so dense pages pan and redraw faster.
- Add pages, notebooks, layers, PDF annotation in a second workspace and import from other formats.
- Test other InkView 6.x models with a digitizer stylus.

Issues and pull requests are welcome. Please run `./scripts/build_pb1030.sh` before submitting.

## License

InkCanvas is under the MIT license ([LICENSE](LICENSE)). It bundles [`stb_image.h`](third_party/stb/stb_image.h) (public domain / MIT) and the Lato font ([license](assets/Lato-LICENSE.txt)). The InkView headers in `third_party/pocketbook-inkview` are a reference-only submodule.
