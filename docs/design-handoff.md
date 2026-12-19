# Designer handoff

InkCanvas is a handwriting app for the PocketBook InkPad One (PB1030). Its starting point is a nearly empty page: a small edge button opens the tools, and drawing returns attention to the canvas. This guide describes the current implementation and the files to use when proposing changes.

## Start here

1. Look at the [canvas and notes grid](images/notes.png), [brushes and shapes](images/brushes.png), and [gesture reference](images/gestures.svg). These are reference images, not proof of the current device build; check the running app for the final state.
2. Read [Using InkCanvas](../README.md#using-inkcanvas) for the controls and gestures, then try them on a PB1030 if available.
3. For each proposal, show the canvas before and after the interaction, the open panel, selected and disabled states, and how the user returns to drawing. Include both left and right toolbar placement when relevant.
4. Review the change on the physical reader with a stylus and fingers. Record firmware version, build version, orientation, test steps and any visible delay or ghosting.

## Experience to preserve

- Keep writing immediate and the canvas prominent. The edge button can be moved to either side; the toolbar opens beside it and hides when drawing starts.
- Support stylus and finger controls. A two-finger drag pans, a pinch zooms, and two- and three-finger taps undo and redo. Finger drawing has its own setting; it must not prevent navigation or palm rejection.
- Make common actions reachable without requiring gestures alone. The toolbar provides undo, redo, zoom and note controls. Holding an icon reveals its label.
- Leave the top and bottom screen edges available for the reader's system swipes. Panels and the toolbar avoid these areas.
- Show destructive actions clearly and retain their confirmation. Preserve the contents and placement of existing notes through edits, saves, undo, exports and reopening.

## Screens and states

| Area | Current behavior | States to review |
|---|---|---|
| Canvas | Open page with movable tool button; tools collapse during drawing | Empty and populated page, both edge positions, pen down and lift |
| Toolbar | Vertical column for brushes, eraser, shapes, selection, insert, undo, redo, zoom, settings and notes | Open and closed, selected tool, unavailable undo/redo, each edge |
| Tool panels | Brushes and shade, eraser, shapes, insert, zoom and settings open beside the toolbar | Selected option, long labels, panel dismissal, limited screen space |
| Notes | Thumbnail grid with create, open, rename, delete and export actions | Empty and populated grid, long titles, delete confirmation |
| Selection and placement | Lasso or select an item, then move, resize, duplicate, delete or finish; text and images have placement controls | Selection outline, drag and lift, cancel, confirm, mixed content |
| Pages and layers | Settings opens page and layer controls | Multiple pages, hidden and locked layers, switching and adding |
| Feedback | Hints, tooltips, save errors and confirmations appear over the page | Visible text, dismissal, recoverability, overlap with controls |

## Designing for this screen

- The target framebuffer is 1404 × 1872 pixels in portrait. The UI also calculates layout for landscape; verify actual orientation and scale on the device. Layout values in code are virtual units, not fixed pixels. See `UiLayout` in [chrome.hpp](../src/ui/chrome.hpp).
- The interface is grayscale. Check contrast and distinguish selected states by more than a subtle shade. The six ink shades are `0`, `42`, `85`, `128`, `170` and `210` on a scale where `0` is black and `255` is white.
- E Ink has distinct fast and grayscale refresh behavior. During pen motion, gray ink uses a black dot pattern and settles to grayscale after inactivity or lift. A screenshot cannot show latency, transient patterns, ghosting or missed panel updates. See [engineering notes](engineering.md#performance).
- The device handles edge swipes and parts of text entry. Avoid assuming that a mockup controls every system surface.
- Check finger targets at device scale and with either hand. Test a resting palm, stylus input, and touch navigation together; appearance alone cannot validate input behavior.

## Assets and implementation

| Need | Source |
|---|---|
| UI icon paths | [assets/icons.json](../assets/icons.json), 24 × 24 SVG path coordinates |
| Labeled, editable icon reference | [icon-reference.svg](images/icon-reference.svg) |
| Launcher icon artwork | `launcher()` in [gen_icons.py](../scripts/gen_icons.py); generated BMP files are in [assets](../assets/) |
| Icon and glyph masks | [art.hpp](../src/ui/art.hpp), generated; do not edit by hand |
| Toolbar, panel layouts, labels and hit targets | [notes_ui.hpp](../src/notes/notes_ui.hpp) |
| Shared layout, text and drawing primitives | [chrome.hpp](../src/ui/chrome.hpp) |
| Input and gesture handling | [input](../src/input/) and [notes_workspace.hpp](../src/notes/notes_workspace.hpp) |

The icon reference is an overview, not a component library or an export of every drawn UI element. Some controls are drawn in code. The atlas uses Lato Bold; native labels can be used where the atlas does not cover the text. Font licensing is in [Lato-LICENSE.txt](../assets/Lato-LICENSE.txt).

To update icon paths, edit `assets/icons.json`, preserving icon names and order unless the corresponding C++ references are updated. Run `make icons` with the dependencies listed in [Development](../README.md#development). Commit the source and regenerated files together. To refresh only the SVG reference, run `python3 scripts/icon_reference.py`; this needs only Python's standard library.

## Proposing a change

Provide editable artwork or a link to it, screen dimensions and orientation, intended interaction, all affected states, and any copy. Identify any changed gesture or existing workflow. If a design depends on a particular refresh, animation or response time, describe the desired behavior and validate it with a developer on the reader. Include the build and firmware used for feedback, and distinguish a mockup from a device observation.

For developers implementing a proposal, run the host and ARM checks in [Development](../README.md#development), then repeat the relevant interactions on hardware. Host and QEMU checks cannot establish physical panel response, touch feel or legibility.
