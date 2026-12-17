![InkCanvas banner](docs/images/hero-banner.svg)

# InkCanvas

[![CI](https://github.com/alhussein-jamil/InkCanvas/actions/workflows/ci.yml/badge.svg)](https://github.com/alhussein-jamil/InkCanvas/actions/workflows/ci.yml)
[![Release](https://img.shields.io/github/v/release/alhussein-jamil/InkCanvas?color=141414)](https://github.com/alhussein-jamil/InkCanvas/releases/latest)
[![License: MIT](https://img.shields.io/badge/License-MIT-2E7D32)](LICENSE)
![C++20](https://img.shields.io/badge/C%2B%2B-20-00599C?logo=cplusplus&logoColor=white)
![Platform](https://img.shields.io/badge/PocketBook-InkPad%20One%20(PB1030)-333333)

**InkCanvas is a fast, offline handwriting app for the PocketBook InkPad One (PB1030).** It gives the stylus an infinite, zoomable canvas with pressure-aware brushes, shapes, lasso editing, notes management and PDF/SVG/PNG export. It runs as a native InkView application with no network access, no accounts and no background services.

The project is written as a foundation to build on: a small C++20 codebase with clear layering, an automated test suite, an ARM emulator test and reproducible release packages.

**[Highlights](#highlights)** · **[Install](#install)** · **[Using InkCanvas](#using-inkcanvas)** · **[Performance](#performance)** · **[Reliability](#reliability-and-data-safety)** · **[Architecture](#architecture)** · **[Development](#development)** · **[Roadmap](#roadmap-and-collaboration)**

<p>
  <img src="docs/images/brushes.png" width="32%" alt="Brush palette, sample strokes and shapes">
  <img src="docs/images/notes.png" width="32%" alt="Notes grid and drawing toolbar">
</p>

*Previews are rendered by the test suite from the app's own framebuffer; they are not device photographs.*

## Highlights

- **Ink starts at pen contact.** The first pen contact is drawn and sent to the display before any other work. On a PB1030 the app needs about 0.1 ms from receiving pen-down to submitting the screen update ([details](#performance)).
- **Infinite canvas.** Pan and zoom from 15% to 600% with two fingers, with a transient mini-map; jump back to 100% or fit all content.
- **Five brushes, six shades.** Pen, pressure brush, graphite pencil, chisel marker and highlighter, with an adjustable width and a live preview.
- **Shapes.** Line, arrow, rectangle, circle, triangle and coordinate axes, plus hold-to-snap: pause the stylus for 350 ms at the end of a freehand stroke to turn it into a clean shape.
- **Editing.** Stroke or brush eraser (including the stylus eraser end and side button), lasso to move, duplicate or delete strokes, and undo/redo for every edit.
- **Text and images.** Insert typed text (with math shortcuts such as `^2`, `<=`, `->`, `\pi`, `\sqrt`, `\sum`) and PNG, JPG or BMP images; move, resize, edit or remove them later.
- **Paper templates.** Blank, dot grid, square grid, ruled and isometric.
- **Notes.** Thumbnail grid, one-tap new note, rename, and two-tap delete.
- **Export.** Vector PDF and SVG, plus a grayscale PNG of the current view, with no external libraries.
- **Palm rejection.** The stylus always takes priority; resting hands and touches shortly after a pen lift are ignored.

## Install

### From a release (recommended)

1. Download `InkCanvas-<version>-pb1030.tar.gz` and its `.sha256` file from [Releases](https://github.com/alhussein-jamil/InkCanvas/releases/latest), and check it with `sha256sum -c InkCanvas-<version>-pb1030.sha256`.
2. Connect the reader over USB and extract the archive at the root of its storage. It contains only `applications/InkCanvas.app`, `applications/inkcanvas/` and `applications/icons/`.
3. Eject the reader safely. InkCanvas appears under **Applications**.

The same archive works on every PB1030; nothing in it is device-specific.

### From source, with a home-screen tile

With the reader mounted (for example at `/run/media/$USER/PB1030`):

```sh
./scripts/build_pb1030.sh
./scripts/deploy_pb1030.sh /run/media/$USER/PB1030
```

The deploy script verifies each copied file and also adds an InkCanvas tile to the home screen by editing `system/config/desktop/view.json`. It keeps all other entries, saves the original as `view.json.before-inkcanvas`, and refuses to overwrite a conflicting entry. It also installs **InkCanvas Rescue**, a second launcher that stays reachable from **Applications** if the home-screen tile is ever reset.

### Uninstall

Delete `applications/InkCanvas.app`, `applications/InkCanvas Rescue.app`, `applications/inkcanvas/` and `applications/icons/desktop_app_inkcanvas*.bmp`. If you used the deploy script, restore `view.json.before-inkcanvas` or remove the `U_InkCanvas` entry. Your notes in `InkCanvas/` are left untouched.

### Compatibility

| | |
|---|---|
| Tested device | PocketBook InkPad One (PB1030), firmware 6.11 |
| Binary | ARMv7 hard-float with NEON, C++ runtime linked statically |
| System dependencies | `libinkview.so`, loaded at run time; glibc (the build reports the highest version it needs) |

Other PocketBook models with InkView 6.11 and a digitizer stylus are likely to work but have not been tested. The InkView functions the app uses are resolved at start-up, and missing optional ones fall back to slower screen updates instead of crashing.

## Using InkCanvas

![Gestures](docs/images/gestures.svg)

| Action | How |
|---|---|
| Show or hide the toolbar | Tap the small badge in the bottom-right corner, or press the menu key. Drawing hides it again. |
| Explain an icon | Press and hold the icon for half a second. |
| Brush, shade, width | **Pen** icon. |
| Erase | **Eraser** icon (stroke or brush mode), the stylus eraser end, or the side button. **Clear** asks for a second tap. |
| Shapes | **Shapes** icon, or hold the stylus still for 350 ms at the end of a stroke. |
| Select | **Select** icon: tap text or an image to edit it, or draw a loop around strokes to move, duplicate or delete them. |
| Insert | **+** → Text or Image. Put images in `InkCanvas/Images/` (also searched: `Downloads`, `My pictures`, `Photo`). |
| Pan and zoom | Two-finger drag or pinch, or the zoom pill (**100%** / **Fit**). |
| Undo / redo | Two-finger tap / three-finger tap, the toolbar arrows, or the hardware page keys. |
| Notes | **Menu** icon: open, create, rename, delete and export notes. |
| Finger drawing | Off by default once a stylus has been used; turn it on in the toolbar. |

The reader's system top and bottom swipe gestures keep working while you write with the stylus. They are paused only while finger drawing is on or an item is being placed, so a finger stroke near the edge doesn't open a system panel, and they are restored when the app closes.

## Performance

E Ink readers are slow displays, so InkCanvas spends very little time between a pen event and the screen update:

- **Pen-down.** The first contact is rasterized and submitted with the fast handwriting waveform (`PartialUpdateHandwrite`) right away. If InkView delivers several samples in one batch, the first one is shown before the rest are processed. Toolbar or badge redraws caused by a pen-down are delayed until the pen lifts, so they never enlarge the first ink update.
- **Measured on a PB1030:** 93 µs on average, 142 µs at most, from receiving pen-down to submitting the screen update (19 strokes). The app records this in memory and writes one summary line to `InkCanvas/launch.log` when it closes. The time the display takes to physically show the ink is outside the app's control and is not included.
- **Drawing.** Each new stylus sample redraws and refreshes only the small area around it. Strokes use NEON-accelerated 8-bit rasterization and are smoothed with quadratic curves.
- **Navigation.** Panning shifts the existing image and draws only the newly exposed strip; refreshes are paced to the panel's fast waveform. Strokes are found through a spatial index, so large notes stay responsive.
- **Saving.** Autosave runs 2 s after the last input, on a background thread at lower priority. The UI thread only takes a flat in-memory copy of the note.

`make bench` replays fixed drawing, shape, pan and erase sessions on a page with about 1,800 strokes and reports host timings. Use it to catch regressions; it does not measure the device.

## Reliability and data safety

- **Atomic saves.** Every file (notes, thumbnails, titles, settings) is written to a temporary file, flushed with `fsync`, renamed over the original, and the directory is synced. A crash or power loss leaves either the old file or the new one, never a partial one.
- **Failed saves are not lost.** If a background save fails (for example, the storage is full), the note stays marked as changed, a warning is shown, and the save is retried.
- **Strict loading.** Note files are parsed with bounds checks and limits on stroke count, points per stroke, item size and image dimensions. Corrupt or hostile files are rejected instead of crashing the app, and the app opens a new note rather than overwriting the unreadable one.
- **Safe deletion.** Deleting the open note first finishes any pending save, then opens another readable note, or creates a new one if none can be read.
- **No exceptions.** The code is built with `-fno-exceptions`; file-system calls use error codes, so unexpected storage errors cannot abort the app.
- **Bounded logs.** The launcher keeps `InkCanvas/launch.log` under 256 KB.

### Where data lives

All data stays in `InkCanvas/` on the reader's storage (`/mnt/ext1/InkCanvas`):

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

The app is split into layers so that new features, or a whole new workspace, can reuse the rendering, input and platform code:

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

- **`platform/`** is the only code that talks to InkView. It turns InkView events into pointer frames, copies dirty rectangles to the task framebuffer, and picks the waveform for each refresh. InkView is loaded with `dlopen`, so the binary depends only on the system C and math libraries.
- **`app/`** defines `WorkspaceView`: input in, refresh requests out. The notes workspace is one implementation; a reader or annotation workspace could be another.
- **`notes/`** contains all note logic. It has no InkView dependency and is tested entirely on the host.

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

The same checks run in [CI](.github/workflows/ci.yml) on every push. Pushing a `v*` tag runs them again and publishes the release archive ([release workflow](.github/workflows/release.yml)). The build version is printed in `launch.log` at start-up.

The emulator cannot judge stylus feel, display waveforms, battery use or firmware differences, so check those on a device before a release.

## Roadmap and collaboration

InkCanvas is ready for daily use and designed to grow. Areas where it can improve:

- **Display pipeline.** End-to-end latency on the glass (stylus to visible ink) has not been measured with a high-speed camera. Help with waveform selection and the handwriting update path would make the biggest difference.
- **Input.** Using hardware timestamps and stylus tilt, and getting pen samples without the multi-touch container, would improve stroke accuracy and pressure response.
- **Rendering.** Faster variable-width, pencil and highlighter strokes would speed up full redraws and panning on very dense pages.
- **Features.** Pages and notebooks, layers, PDF annotation as a second workspace, and import from other formats.
- **More devices.** Confirming other InkView 6.x models with a digitizer stylus.

Issues and pull requests are welcome. Please run `./scripts/build_pb1030.sh` before submitting.

## License

MIT, see [LICENSE](LICENSE). Bundled third-party components: [`stb_image.h`](third_party/stb/stb_image.h) (public domain / MIT) and the Lato font ([license](assets/Lato-LICENSE.txt)). The InkView headers in `third_party/pocketbook-inkview` are a submodule used for reference only.
