# Old Roadmap Goal Summary

## Achieved

1. Pen-down timing and hardware timestamp instrumentation are implemented. The device runbook separates app submission cost from panel-visible latency.
2. Pointer samples preserve pressure, tilt, tool bits and timestamps. Extra digitizer samples are separated from the InkView multi-touch container.
3. Variable-width pencil and highlighter rasterization uses bounded point and segment budgets. The benchmark covers dense 20-page brush runs.
4. Notebook MVP support includes pages, notebooks, layers, `.inkc`/`.indb` storage, undo/redo and bounded PDF export. Supported image, note, notebook and PDF attachment imports are tested.
5. Cross-model compatibility uses InkView capability probes and a real-device matrix. The matrix does not claim support before target-device evidence.
6. README presentation is centered, readable and free of offline and promotional claims.
7. Desktop and mobile README previews were rendered and inspected.
8. Host tests, ARM/QEMU tests, launcher checks, icon checks, benchmark and ABI checks pass.

## Verification

- `./scripts/build_pb1030.sh`: PASS
- `make bench`: PASS
- `python3 src/tests/test_launcher.py`: PASS
- `make check-icons`: PASS
- Independent Inspector: PASS in iteration 2
- PB1030 package deployed and verified on `/run/media/ajvendetta/PB1030`

## Iteration History

- Iteration 1: Inspector found README SVG/intro claims about offline operation and unsupported fast response. Verdict: FAIL.
- Iteration 2: Builder removed those claims and reworded the presentation. Independent verification: PASS.

## Key Resolutions

- Removed `Offline notes`, `Fast pen response` and numeric PB1030 latency claims.
- Preserved the distinction between app-side submission timing and camera-measured panel latency.
- Kept PDF work limited to supported attachment and bounded export behavior instead of claiming arbitrary third-party PDF layout support.

## Recommendations

- Run the camera procedure on the installed PB1030 with 30–50 contacts before publishing panel-visible latency.
- Fill the real-device matrix after stylus, palm, pressure, tilt and export checks on each target model and firmware.
