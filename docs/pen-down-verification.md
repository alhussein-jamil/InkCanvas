# Pen-down latency verification

InkCanvas measures app-side pen-down work, but that measurement is not panel-visible
latency. Use a high-speed camera and a synchronized reference marker before publishing
a device latency number.

## Record

For each run, record:

- device model and firmware
- InkView version, if exposed
- stylus model
- camera frame rate and shutter mode
- refresh waveform selected
- the timestamp source reported by `libinkview.so`
- app-side `InkCanvas: pen-down to screen update` log
- app-side `InkCanvas: hardware timestamps on pen-down` log

## Hardware setup

1. Use a camera that can record at least 500 fps, with 1000 fps or more preferred.
2. Fix the camera and reader rigidly; do not hand-hold either device.
3. Place a ruler or printed scale in the same focal plane as the panel.
4. Use the highest shutter speed that remains readable and disable autofocus drift.
5. Illuminate the stylus tip and panel edge without glare. An external LED can mark
   an app-controlled trigger in the same frame.

## Run

1. Start from a stable full image with InkCanvas open and the toolbar hidden.
2. Point the tip at a location clear of UI chrome.
3. Start recording, then make 30 to 50 separate pen-down/pen-lift contacts.
4. Use a regular interval and vary neither force nor position between runs.
5. Stop with the tip removed and keep the files unchanged.
6. Replay frame-by-frame and mark:
   - first frame with physical stylus contact,
   - first frame in which any changed panel pixel is visible,
   - first frame in which the whole first segment is visible.
7. Convert frame indices to milliseconds from the camera timestamp.

The camera result is the lower bound from the first physical contact to visible panel
change. Keep InkView batching, panel waveform and handwrite update policy in the
same result row. Do not compare an app-only microsecond log directly with a camera
millisecond result.

## App log interpretation

At hide or exit, InkCanvas reports the app's submission interval for pen-down samples.
The log is a software result, not evidence that e-paper pixels changed.

`hardware timestamps on pen-down` reports whether `IvPointer.timems` was available
for a contact. It does not infer accuracy or latency from a nonzero value.

Run the host and ARM checks first:

```sh
make test
make qemu-test
./scripts/build_pb1030.sh
```

Then run real-device captures and attach one camera clip, frame index table and
summary to the release record. A result for one firmware or model must not be copied
to another model.
