# Real-device compatibility matrix

InkCanvas probes InkView capabilities rather than assuming an unknown model has the
PB1030 API set. A matrix entry becomes supported only after a real run on that exact
model and firmware.

## Matrix

| Model | Firmware / InkView | MT | Pressure | Tilt | Hardware timestamp | Handwrite update | Camera result |
|---|---|---:|---:|---:|---:|---:|---|
| PocketBook InkPad One (PB1030) | 6.11 build target | probe | probe | probe | probe | probe | pending external camera run |
| Other model | untested | untested | untested | untested | untested | untested | not measured |

The PB1030 row is a build and mock-verification target, not a claim about
cross-model or cross-firmware behavior. Probe values are written to
`InkCanvas/launch.log` as capability lines and can differ at runtime.

## Device runbook

1. Install the release package and record the build hash and ABI report.
2. Remove or preserve existing `InkCanvas/` data as appropriate for the test.
3. Launch InkCanvas and let it finish initialization.
4. Capture `InkCanvas/launch.log` for the capability report.
5. Verify stylus draw, pen lift, pressure, side/eraser tools and tilt when supported.
6. Rest a palm on the panel while drawing and verify that only the stylus creates ink.
   On a note with existing gray marks, start a two-finger pan, then put the pen down while one finger stays on the screen. The old view should disappear on pen-down without lifting the finger or refreshing. A pan interrupted within 180 ms of starting should roll back; a longer pan should keep its new position.
   With finger drawing enabled, start drawing over a gray mark with a finger, then put the pen down elsewhere. The canceled finger ink should disappear and the original shade should return while the pen is still down.
7. Exercise two-finger pan/zoom and two-/three-finger undo/redo. Swipe home with the toolbar hidden, reopen InkCanvas, then try Home and notifications with the toolbar both open and hidden, with finger drawing on and off, and with the stylus held near the screen. Every swipe must reach the reader, including right after tapping a toolbar icon, panning, or dragging the tool button. Hold the tool button, drag it quickly to the other side, check it keeps up with the finger and check it snaps and stays there after a restart. Open the toolbar and check the column opens on the button's side with its arrow pointing at the button. Put the pen down, or write with a finger with finger drawing on, and check the tool button disappears as soon as it touches the screen, not when it lifts. Open Settings, tap outside it with a finger and check it closes; tap outside again and check the toolbar hides. `launch.log` lines `update kind ... took N ms` flag slow screen updates.
   For panning, try a short flick and a sustained drag on a dense note, both with two fingers and with the Move tool. Check that the view tracks during the gesture and settles at the last position on lift. Look for repeated slow `update kind 2` calls or `full container` warnings.
8. Create, reopen and corrupt-save test notes; verify layers and page switching.
9. Export PDF, SVG and PNG and open each file outside the reader.
10. Run the [pen-down camera procedure](pen-down-verification.md) with 30 to 50 contacts.
11. Fill the matrix row with measured results and attach the raw log and clip.

Do not mark a feature supported because the InkView library contains a symbol.
Mark it supported only after host/ARM checks and the relevant real input or camera
evidence pass on the target firmware.
