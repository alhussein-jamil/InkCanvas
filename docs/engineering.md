# Engineering notes

## Performance

Set `INKCANVAS_DISPLAY_TRACE=1` before launch to log the last 128 busy, release and submit events on hide or exit. Each record contains monotonic microseconds, update kind, contact state and rectangle. The trace contains no page pixels or titles. Compare it with video of a physical reader to diagnose flashes. The queued-view histogram measures how long the app held a busy transition.

InkCanvas logs app-side pen-down update submission timings on hide or exit. This measures when the app submits a refresh, not when ink appears on the screen.

- **Page navigation.** The strip reuses up to three fitted previews by page ID and content revision. A different notebook or page count invalidates the strip. Leaving an untouched compact page releases its decoded canvas when the camera is unchanged. The resume sidecar stores an index and page ID. A valid checkpoint takes priority and recovers its own page even if the notebook header names another page.
- **First contact.** InkCanvas submits the first pen sample before processing the rest of the batch. On the PB1030’s 8-bit framebuffer, all freehand brushes use `PartialUpdateHandwrite`. The tool button hides as soon as the pen lands, but its erase goes out as a second update right after the first ink update. A grayscale repaint follows when the pen lifts.
- **Drawing.** New strokes on an unobstructed top layer go directly onto the canvas. When a brush needs to replace its initial dot, InkCanvas redraws that area. When another layer or tool overlaps it, InkCanvas redraws the affected region in order. Gray motion updates can share an 8 ms interval. Pen-down and lift bypass this delay.
- **Gray preview.** While writing, the reader displays gray ink as a fixed pattern of black dots. Retracing a line only sends a handwriting update if the pattern changes. After 180 ms of inactivity, the next timer tick refreshes the affected area, including solid black ink. This restores strokes even when the panel missed a handwriting update. The canvas, saved notes and exports retain full grayscale throughout. Readers without an 8-bit framebuffer or idle timer use grayscale updates directly.
- **Long strokes.** The renderer bounds the number of samples and segments per stroke, prioritizing reversals over straight runs. The note retains all recorded points. Contacts over one million points split into overlapping segments with a shared stacking order and one undo action.
- **Tool button drag.** The button is black and white, so it moves with the same `Handwrite` (DU) updates as ink, at most once every 40 ms at the latest finger position. Dropping it repaints the trail in grayscale.
- **Lasso.** While you drag, only an outline moves over a cached copy of the page. The selection is redrawn once, on lift.
- **Menu transitions.** InkView reads a shared framebuffer. If the controller is busy and a timer is available, the app holds settled UI updates for up to 250 ms before writing to that buffer. It combines the affected rectangles and copies the latest view once. Pen input and live pan previews bypass the queue. Closing menus does not schedule a clearing flash.
- **Refresh.** Fast previews can skip unchanged framebuffer pixels. Settled updates cover the requested region. After one second of quiet, a grayscale replay repairs missed ink or preview transitions outside the most recent stroke. A full-screen update supersedes the replay. The manual refresh control requests a clearing pass.
- **Panning.** On sparse pages only the marks and map need repainting. The grid stays still during a drag and returns to its canvas position on lift. Dense pages shift the existing image and redraw newly exposed strips. At 400 strokes or more, the renderer can reuse up to 64 grayscale tiles of 128 × 128 pixels. Each gesture starts with an empty cache. Narrow strips and large jumps bypass the tiles. Pinch previews reuse up to 4 MiB of clean draft pixels, simplify short runs of points and restore the original detail on lift. When input events queue up, InkCanvas prioritizes the latest position over intermediate previews. When you lift, a grayscale redraw shows the final position. A spatial index finds the strokes in the exposed strip, even on large notes.
- **Saving.** The workspace captures edited ink on the input thread. The worker writes a complete atomic notebook. A 40 MiB cache holds immutable ink data from inactive pages and drops each entry before editing that page. Unopened pages of 4 KiB or more retain their validated serialized payloads. The reader validates all pages before editing, reconstructs the active canvas, and decodes previews on demand. A full save follows 2 seconds of inactivity or roughly 10 seconds of editing at the next safe boundary. Checkpoints require 450 ms of idle time and are spaced at least 8 seconds apart. The worker streams the base fingerprint in 32 KiB chunks. The 32 MiB checkpoint limit applies to the edited page. The writer measures serialized content before hashing and streams images directly from shared buffers.
- **Memory.** Undo moves new strokes between history and the canvas. History accounts for ink buffers and shared image pixels. The active page has a 16 MiB target and retains its latest action even when larger. Inactive histories share a 32 MiB budget on page changes. These targets exclude live pages and jobs in flight.
- **Display timing.** On hide, InkCanvas logs call counts, areas, means and maxima. Histograms report upper bounds in microseconds at p50, p95 and p99 for pen-down submission, input and rendering, framebuffer work, retries and firmware calls. These do not measure visible panel latency.

## Reliability and data safety

- **Atomic saves.** InkCanvas writes notebooks, thumbnails, titles and settings to temporary files. It requests a file sync before renaming and a directory sync afterwards. Power-loss behavior depends on the storage device and its filesystem.
- **Save retries.** If a background save fails, for example when storage is full, InkCanvas warns you, keeps the edits marked as unsaved and retries.
- **Unreadable notes.** The loader checks bounds and limits the stroke count, points per stroke, item size and image dimensions. It rejects corrupt or hostile files and opens a new note without overwriting the unreadable one.
- **Deletion.** Deletion and restoration record the file set in `.trash/pending` and move the primary notebook last. Startup reunites the recorded sidecars with the primary. A missing file or collision stops recovery to avoid overwriting data. Restoration prefers the original ID and uses a free one on collision. Permanently deleting a note requires a separate confirmation.
- **Storage errors.** The build uses `-fno-exceptions`. File-system calls return error codes, so unexpected storage errors can't abort the app by throwing.
- **Bounded logs.** The launcher keeps `InkCanvas/launch.log` under 256 KB.

### Where data lives

InkCanvas keeps its data in `InkCanvas/` on the reader (`/mnt/ext1/InkCanvas`):

| File | Contents |
|---|---|
| `<note>.indb` | Complete notebook with pages and layers (version 1, continuous canvas only). Notebooks carrying newer format versions or unsupported trailing sections are rejected without overwriting them. |
| `welcomed`, `home-theme`, `alphabetic` | Guide completion marker, Home palette (0 for Paper, 1 for Ink) and sort order (0 for recent, 1 for A to Z). |
| `<note>.inkc` | Standalone page format. Reads versions 1–5. Existing standalone notes open normally and save to `.indb` when edited. |
| `<note>.thumb`, `<note>.title`, `<note>.folder`, `folders` | Grid thumbnail, title, note folder assignment, and folder registry |
| `<note>.indb.journal` | Active-page recovery checkpoint |
| `<note>.page` | Resume position for this notebook. Browsing alone leaves `.indb` unchanged. |
| `<note>.svg`, `.png`, `.pdf` | Shareable exports |
| `.trash/` | Deleted notebooks and associated metadata |
| `preset-0`, `preset-1` | Toolbar brush, width and shade presets |
| `last-board`, `ink-width`, `finger-draws`, `brush-eraser`, `digitizer`, `pen-profile`, `zoom-lock` | Settings |
| `Images/` | Images to insert and exported editable notebooks |
| `launch.log` | Launcher and diagnostic output |

