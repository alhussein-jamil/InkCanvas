![InkCanvas — Handwritten notes for PocketBook InkPad One](docs/images/hero-banner.svg)

[Download for PB1030](https://github.com/alhussein-jamil/InkCanvas/releases/latest) · [Install](#install) · [Using InkCanvas](#using-inkcanvas) · [Development](#development) · [Design guide](docs/design-handoff.md)

InkCanvas is a handwriting app for the **PocketBook InkPad One (PB1030)**. Each notebook holds continuous pages. Write across the screen, zoom out to see the whole sketch, or put construction lines on a layer you can hide later. The toolbar slips away when you start drawing.

<p align="center">
  <a href="docs/images/notes.png"><img src="docs/images/notes.png" width="32%" alt="Home with folders, a recent notebook and three illustrated notes"></a>
  <a href="docs/images/brushes.png"><img src="docs/images/brushes.png" width="32%" alt="The same stroke drawn with all five brushes"></a>
  <a href="docs/images/pages.png"><img src="docs/images/pages.png" width="32%" alt="Page previews for oscillations, data and geometry"></a>
</p>

## Install

1. Download the PB1030 archive and matching checksum from [Releases](https://github.com/alhussein-jamil/InkCanvas/releases/latest). In the download directory, run `sha256sum -c InkCanvas-<version>-pb1030.sha256`, replacing `<version>` with the release tag.
2. Connect the reader by USB. If you already use InkCanvas, back up the entire `InkCanvas/` data folder, including hidden files.
3. Extract the archive at the root of the reader’s storage. Eject safely and open **Applications → InkCanvas**.

This guide describes the current source tree. Check the release notes for the features in a published build. InkCanvas targets InkView 6.11 on the PB1030. Other models are untested.

<details>
<summary>Install a local build with a Home screen tile</summary>

After installing the [build dependencies](#development), run these commands with the reader mounted. Substitute its actual mount path.

```sh
./scripts/build_pb1030.sh
./scripts/deploy_pb1030.sh "/run/media/$USER/PB1030"
```

The deploy script verifies the copied files, backs up `system/config/desktop/view.json` as `view.json.before-inkcanvas` and registers the tile. It stops on a conflicting entry. If a reset removes the tile, open **Applications → InkCanvas Rescue**.

</details>

<details>
<summary>Uninstall without deleting notes</summary>

Remove `applications/InkCanvas.app`, `applications/InkCanvas Rescue.app`, `applications/inkcanvas/` and `applications/icons/desktop_app_inkcanvas*.bmp` if present. If you registered the tile, remove the `U_InkCanvas` entry from `system/config/desktop/view.json`. Keep the top-level `InkCanvas/` folder.

</details>

## Using InkCanvas

Tap **+** on Home to start a notebook. The clock row resumes the last one. Tap the button at the screen edge to open the toolbar. Hold an icon for help, or hold and drag the edge button to move it to either side.

![Drag two fingers to pan, pinch to zoom, tap two fingers to undo or three to redo](docs/images/gestures.svg)

Zoom ranges from 15% to 600%. Tap the percentage to fit the drawing, reset to 100% or lock zoom while panning. The stylus takes priority over touch. Enable finger drawing in the toolbar settings. Use a finger for system gestures at the top and bottom edges.

### Writing and editing

| Tool | How to use it |
| --- | --- |
| [Pen](docs/images/presets.png) | Choose a fineliner, pressure brush, pencil, marker or highlighter. Adjust width for any brush. The highlighter has a fixed gray tone. Other brushes also offer six shades. Tap **A** or **B** in the panel to save those settings, then use the matching toolbar bookmark to recall them. |
| Eraser | Erase part of a line or a whole stroke. The stylus side button and eraser end also work. The trash icon clears only the active layer after confirmation. Hidden and locked layers stay intact. |
| Shapes | Open **+** on the canvas to pick a shape, or hold the pen still for 500 ms at the end of a stroke to snap it. |
| Lasso | Loop around ink, text or images. Drag to move, pull a corner to resize, or duplicate or delete the selection. Ink-only selections also support rotation and width changes. |
| Insert | Tap **+** on the canvas for shapes, text or **Image / Import**. Text accepts shortcuts such as `^2`, `->`, `\pi` and `\sqrt`. **Image / Import** opens the full-screen file explorer with quick shortcuts (`Storage`, `Images`, `Photo`, `Dropbox`, `Downloads`/`Pictures`) and folder navigation for PNG, JPG, BMP, INKC and INDB files. |
| Settings | Choose blank, dotted, square, ruled or isometric paper. Adjust pen pressure, tilt and prediction here. |

### Pages, layers and folders

Open the **notebook icon** to switch pages. Tap a preview or enter a page number with **#**. The pencil renames the selection and **+** adds a page. The restore arrow brings back the last removed page, even after you browse other pages. Renaming or adding a page replaces that restore action.

Tap the [stack icon](docs/images/layers.png) to switch to layers. Tap a name or use **#** to select a layer. Selection leaves your undo history intact. Each row has an eye to toggle visibility and a lock to prevent edits.

The house icon saves and returns to Home. Tap a title to rename it or **…** to rename, **Share / Export**, move a note or send it to trash. Hold a card to select several notes. Search within a folder or switch to **All notes**. Restore deleted notebooks from **Home → Settings → Recently deleted**.

### Sharing and backups

Open **Share & Export** from a note's **…** menu on Home, the **Document** panel header, or **Settings**. Pick a destination chip (`InkCanvas`, `Dropbox`, `Downloads`/`Photo`, or **Folder…** to choose any directory in the file explorer), and tap the filename field to rename the export before saving.

| Format | Contents |
| --- | --- |
| PDF | Visible content on each selected page, fitted to a grayscale image. Enter a page or range such as `2-6`. |
| PNG | Visible canvas |
| SVG | Simplified vectors for the current page. Pressure, texture and paper can look different. |
| INDB | Editable notebook (`InkCanvas/Images/` by default). Open it through **+ → Image / Import** to import a copy. A legacy `.inkc` file imports as a page. |

InkCanvas queues a save after two seconds of inactivity or at a stroke boundary after about ten seconds of continuous writing. A recovery checkpoint can preserve more recent edits. Changes since the last successful save or checkpoint can still be lost.

**If a save fails, keep InkCanvas open.** Free up space or reconnect storage, then tap **Retry**. **Save an editable copy** switches to a new notebook in the same folder. See [storage and recovery](docs/engineering.md#reliability-and-data-safety) for file locations and limits.

## Development

The C++20 app loads `libinkview.so` at runtime. Only the platform bridge depends on InkView. Host unit tests live in `tests/unit/`, launcher tests in `tests/launcher/test_launcher.py`, and benchmarks/audits in `benchmarks/` (`bench_input.cpp`, `storage_probe.cpp`, `workflow_audit.cpp`). Both the ARMv7 hard-float binary under QEMU (`make qemu-test`) and the host binary (`make emu-test`) run against the unified PB1030 hardware emulator in `emulator/headless.cpp`, while the interactive SDL2 desktop emulator lives in `emulator/gui.cpp`. See the [engineering notes](docs/engineering.md#module-layout) for the refactored source layout.

![InkView input reaches the workspace, which renders screen updates and sends snapshots to a save worker](docs/images/architecture.svg)

On Debian or Ubuntu, install the toolchain and run the same checks as [CI](.github/workflows/ci.yml).

```sh
sudo apt-get install g++ g++-arm-linux-gnueabihf binutils-arm-linux-gnueabihf qemu-user file python3
./scripts/build_pb1030.sh
make bench audit audit-workflows
```

| Command | Result |
| --- | --- |
| `make test` | Host tests for ink, input, notebook workflows, storage and recovery |
| `make qemu-test` | ARM build and unified PB1030 emulator tests (under QEMU, including VFP `d8`–`d15` guard) |
| `make emu-test` | Host PB1030 emulator tests (poisoned 4-buffer `/dev/ebc`, platform regressions, palm/sleeve/finger chaos) |
| `make emu` | Interactive SDL2 PB1030 emulator with live EBC DMA pool thumbnails, waveform overlays, and chaos hotkeys |
| `./scripts/build_pb1030.sh --dist` | Tested archive and checksum in `build/dist/`, plus an ABI report |
| `make screenshots` | Refresh the five screenshots from host tests using FFmpeg |
| `make icons` | Rebuild the atlas, launcher icons and [icon reference](docs/images/icon-reference.svg) with `python3-cairosvg`, `python3-pil` and `fonts-lato` |

In the interactive emulator (`./scripts/run_emulator.sh`), drag with the left button to draw, right-drag for two-finger pan, and scroll to pinch zoom. Hotkeys toggle chaos scenarios and hardware keys: `[P]` bare palm (1–4 shifting contacts), `[S]` t-shirt sleeve flicker, `[T]` finger taps, `[F]` stylus/finger mode, `[E]` eraser tip, `[V]` EBC rect and contact overlay, `[G]` real/fast timing, `[O]` poison EBC pool and resume, `[C]` `kEvtPointerCancel`, `[R]` `kEvtRepaint` burst, `[U]`/`[Y]` two/three-finger undo/redo, `[1]`/`[2]`/`[3]`/`[Esc]` hardware keys.

See the [reader experience audit](docs/audit/experience.md) for reproduced bugs, navigation timings and proposed fixes.

Read the [performance audit](docs/audit/README.md) for measurements and remaining device checks, the [engineering notes](docs/engineering.md) for rendering and persistence, or the [design guide](docs/design-handoff.md) for layouts and interaction states.

## License

[MIT](LICENSE). InkCanvas bundles [stb_image](third_party/stb/stb_image.h) and uses [Lato](assets/Lato-LICENSE.txt). The InkView headers in `third_party/pocketbook-inkview` are a reference-only submodule.
