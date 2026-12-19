# Engineering notes

## Performance

InkCanvas logs app-side pen-down update submission timings on hide or exit. This measures when the app submits a refresh, not when ink appears on the screen.

- **First contact.** InkCanvas submits the first pen sample before processing the rest of the batch. On the PB1030’s 8-bit framebuffer, all freehand brushes use `PartialUpdateHandwrite`. The tool button hides as soon as the pen lands, but its erase goes out as a second update right after the first ink update. A grayscale repaint follows when the pen lifts.
- **Drawing.** New strokes on an unobstructed top layer go directly onto the canvas. When a brush needs to replace its initial dot, InkCanvas redraws that area. When another layer or tool overlaps it, InkCanvas redraws the affected region in order. Gray motion updates can share an 8 ms interval. Pen-down and lift bypass this delay.
- **Gray preview.** While writing, the reader displays gray ink as a fixed pattern of black dots. Retracing a line only sends a handwriting update if the pattern changes. After 180 ms of inactivity, the next timer tick refreshes the affected area, including solid black ink. This restores strokes even when the panel missed a handwriting update. The canvas, saved notes and exports retain full grayscale throughout. Readers without an 8-bit framebuffer or idle timer use grayscale updates directly.
- **Long strokes.** The renderer bounds the number of samples and segments per stroke, prioritizing reversals over straight runs. The note retains all recorded points.
- **Tool button drag.** The button is black and white, so it moves with the same `Handwrite` (DU) updates as ink, at most once every 40 ms at the latest finger position. Dropping it repaints the trail in grayscale.
- **Lasso.** While you drag, only an outline moves over a cached copy of the page. The selection is redrawn once, on lift.
- **Refresh.** Fast previews can skip unchanged framebuffer pixels. InkView collision recovery stays enabled. After one second of quiet, the idle timer requests one page-wide grayscale update even when the framebuffer already matches. This covers missed panel transitions outside the most recent stroke. The workspace redraws from the document unless a placement or two-tap cursor is pending. Queued input takes priority. Use **Refresh** for a full clearing pass.
- **Panning.** On sparse pages only the marks and map need repainting. The grid stays still during a drag and returns to its canvas position on lift. Dense pages shift the existing image and redraw newly exposed strips. Pinch previews simplify short runs of points and restore the original detail on lift. When input events queue up, InkCanvas prioritizes the latest position over intermediate previews. When you lift, a grayscale redraw shows the final position. A spatial index finds the strokes in the exposed strip, even on large notes.
- **Saving.** After 2 s of inactivity, the UI captures page snapshots. A background worker writes the notebook, then its thumbnail.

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
| `<note>.indb` | Complete notebook with pages, layers and PDF annotation links. New saves use this file. |
| `<note>.inkc` | Standalone page format. Reads versions 1–5. Existing standalone notes open normally and save to `.indb` when edited. |
| `<note>.thumb`, `<note>.title` | Grid thumbnail and title |
| `<note>.pdf`, `.svg`, `.png` | Exports |
| `last-board`, `ink-width`, `finger-draws`, `brush-eraser`, `digitizer` | Settings |
| `Images/` | Images available to insert |
| `launch.log` | Launcher and diagnostic output |

