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
7. Exercise two-finger pan/zoom and two-/three-finger undo/redo.
8. Create, reopen and corrupt-save test notes; verify layers and page switching.
9. Export PDF, SVG and PNG and open each file outside the reader.
10. Run the [pen-down camera procedure](pen-down-verification.md) with 30 to 50 contacts.
11. Fill the matrix row with measured results and attach the raw log and clip.

Do not mark a feature supported because the InkView library contains a symbol.
Mark it supported only after host/ARM checks and the relevant real input or camera
evidence pass on the target firmware.
