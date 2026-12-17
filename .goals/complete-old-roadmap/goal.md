# Goal: Complete the old roadmap

## User Request

"Look at the old items that are listed inside the roadmap, cross absolutely every single one of them and do them properly. ... make sure everything test everything to the limit ... at the end the Read Me should be also centered ... take pictures of it check them out and make sure it looks good and remove that works offline or any other Hammy stuff that are existing"

## Refined Goal

Address every item in the README roadmap, remove unsupported or promotional language, center the README presentation, and verify the result with the repository quality gates. Software work must be implemented and tested in production-grade form. The connected PB1030 may be used for real-device verification; features that require unavailable hardware or external tools must receive explicit, reproducible verification instructions rather than unsupported completion claims.

## Acceptance Criteria

- [x] Criterion 1: The five old README roadmap items are checked off or replaced by a completed implementation section with linked evidence.
- [x] Criterion 2: Pen-down latency instrumentation captures hardware timestamps where available and the app provides an external high-speed-camera verification procedure.
- [x] Criterion 3: Stylus data is production-ready: monotonic timestamps and tilt are preserved, extra digitizer samples are handled outside the InkView multi-touch container, and host/mock tests cover pressure, tilt, tool classification and timestamp ordering.
- [x] Criterion 4: Variable-width, pencil and highlighter rendering has bounded, tested rasterization; benchmarks show no regression and cover dense/highlighter pages.
- [x] Criterion 5: Pages, notebooks, layers, PDF annotation and import from supported formats are usable as MVPs in the existing app architecture, with host tests for storage, undo/redo, export and corrupt-input behavior.
- [x] Criterion 6: The README has centered header/visual presentation, readable hierarchy and no "offline" claim or promotional "Hammy" wording.
- [x] Criterion 7: The README visual is checked by screenshots at desktop and mobile widths and has no clipped, overlapping or broken content.
- [x] Criterion 8: `./scripts/build_pb1030.sh`, `make bench`, the launcher tests and icon checks pass; the ARM/QEMU build and every host test pass.

## Scope Boundaries

**In scope:**
- All five items currently under "Roadmap and collaboration" in `README.md`.
- Existing C++20/InkView application, storage format, tests and benchmark.
- README layout, wording and visual verification.
- PB1030 and mock InkView verification.

**Out of scope:**
- Cloud sync or account features.
- Full PDF layout engine or support for encrypted, damaged or arbitrary third-party PDF formats.
- Claiming a high-speed-camera or cross-model result without the required real-world measurement.

## Applicable Project Conventions

**Quality gate command:**
- `./scripts/build_pb1030.sh`
- `make bench`
- `python3 src/tests/test_launcher.py`
- `make check-icons`

**Commit convention:**
- Conventional commit prefixes, imperative subject, 72-character limit.
- Builder role marker `[B]`; Inspector role marker `[I]`.
- Assisted-by trailer: `Assisted-by: MAI:Mai-Code-2-Flash`
- No Copilot Co-authored-by trailer.

**Guidelines:**
- No `AGENTS.md`, `CONSTITUTION.md`, `.agents/` guidelines or commit template exists.
- `.github/workflows/ci.yml` is the CI source of truth.

**Rules:**
- Keep `-fno-exceptions` error handling and existing storage safety.
- Preserve InkView compatibility and host/ARM test separation.
