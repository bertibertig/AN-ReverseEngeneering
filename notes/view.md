# UI scale and closer zoom (`view/anview.c`, 2026-11-25)

`anvid.dll` is loaded through the renamed `DDRAW.dll` import
(`patch_widescreen.py --view`) and forwards the DirectDraw functions to the
real `ddraw.dll`. It checks the code bytes of every hook site and installs all
hooks or none.

| Address | Purpose of the hook |
| --- | --- |
| `0x004886f0` | present: composes the frame instead of one Blt |
| `0x00486a30` | layout globals: smaller map view, shorter panel |
| `0x00488280` | keeps the scaled state in step with the mode |
| `0x0048a6a0` | window procedure: mouse mapping, wheel, keys |
| `0x004867e0` | edge scrolling, by physical screen coordinates |

- **Drawing:** the game still draws 1:1 into its back buffer, with a map view
  of screen size / zoom and a panel of screen height / UI scale. Both are
  scaled in software (sharp bilinear) into a 16-bit system memory surface with
  the back buffer's pixel format (without it, Proton gave 32 bpp), then shown
  with one Blt. About 3.5 ms of a 9.5 ms frame at 1920x1080 under Proton.
- **Game's own zoom:** the wheel zooms out by itself (tile size 64..16,
  `0x004afb54`, 16.16). Ours continues beyond 100 %; wheel down returns to it.
- **Map view:** positioned by its centre *tile* (object at `0x004b38ec`,
  +0x24/+0x28, not pixels). On a change it is recreated as on menu return:
  destroy (vtable+0xc), `0x0043b050`, allocate, `0x00443520(x, y)`.
- **Panel:** only rectangle and art are updated; calling the panel's
  vtable 0x10/0x14/0x18 makes its contents and the minimap vanish. The panel
  cave draws every panel above 600 rows in parts, and the sprite name is chosen
  by panel height (`0x004b3878`), not by screen width.

Steps: zoom 100, 115, 130, 150, 175, 200, 250, 300 % (map view at least 640x480); UI
100, 125, 150, 175, 200, 250, 300 % (panel at least 600 rows). Active only above
800x600; menus stay 800x600. Saved in `savegames\an-view.ini`, `[View]`
`Zoom`/`UIScale`.

Known limits: after a live UI change the open list keeps its old height until
a tab is selected again; texts and message boxes in the map area scale with
the zoom.

Untested: Windows, a real display, multiplayer, message boxes while zoomed.
