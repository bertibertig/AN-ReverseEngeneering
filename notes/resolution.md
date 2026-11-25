# Resolution Investigation

## Confirmed code path

The display-mode toggle is the code around `0x0042b0f0`. In the original
executable it does this:

```text
if (current_width == 800) {
    next_width = 1024;
    next_height = 768;
} else {
    next_width = 800;
    next_height = 600;
}
```

The chosen dimensions are written to globals `0x004af3a4` and `0x004af3a8`,
then passed to `initialize_graphics_resolution` at `0x00486a30`.

`select_directdraw_mode_by_width` at `0x0048cbe0` enumerates DirectDraw modes
and checks the requested width plus 15/16-bit color depth. It does not contain
an 800/1024 whitelist and does not compare the height, so the first extension
can use `1920x1080` without changing that selector.

The display configuration is persisted through `savegames\\an.cfg`; the
loader and writer were renamed in the Ghidra project to
`load_display_config` (`0x0040db20`) and `save_display_config`
(`0x0040dce0`).

## First patch (history)

`tools/patch_resolution.py` creates
`patches/AN-resolution-1920x1080.exe` from the unmodified executable. It adds
a third toggle state:

```text
800x600 -> 1024x768 -> 1920x1080 -> 800x600
```

The script validates the original SHA-256 and exact patch-site bytes, uses an
unused zero-filled region in the executable's `.text` padding as a code cave,
and refuses to overwrite an unexpected binary. The original `AN.exe` is never
modified.

The patched PE was smoke-tested under Wine with an Xvfb display. It reached
the game's startup dialog and stayed alive until the test timeout without an
immediate loader or crash error. The supplied directory is missing part of
the installed GOG runtime configuration, so this did not exercise the actual
in-game resolution toggle.

## UI scaling pass (removed 2026-11-25)

`tools/patch_widescreen.py` used to scale UI rectangles (hook on
`FUN_0048b500`) and a background container. Both hooks were gated on
`0x004b3b1c`, believed to be the game session. It is the DirectPlay session:
the hooks never ran in single player, and in multiplayer they would have
distorted the layout at every mode above 800x600. They are gone, together with
the NOPed layout update at `0x0042b142` (needed to update the layout globals
`0x004b3850`-`0x004b38b4` when the option changes) and the NOPed startup
writes. Both patchers now share `resolution_edits()` in
`tools/patch_resolution.py`. Its replacement is `anvid.dll` (`notes/view.md`).

## Side panel, label and mode check (2026-11-25)

- **Panel art:** the side panel (192 x height, vtable `0x004a61c8`, draw
  method `0x00424930`) loads sprite `INTERFACE%d` by width (`0x00483e80` new
  game, `0x0042992a` menu return). `interface.gd` (per race) only has
  `INTERFACE800` and `INTERFACE1024`; panels taller than 600 rows now use 1024
  (chosen by panel height since 549dd22). The draw call
  (`canvas->vtable[9](dest, sprite, source, 0)`) stretches source to dest, so
  the hook at `0x0042497b` draws 1:1 parts (cave `0x004a4800`).
- **Changed flag:** the option callback toggled `0x004b3b37`; with three modes
  1024 -> 1920 -> 800 cleared it and the layout was not rebuilt on return. It
  is set now (`0x0042b151`).
- **Mode check:** `0x0048cbe0` always returns true (falls back to the default
  device). The cycle looks for the mode at 15/16 bit in the enumerated mode
  list (`0x004b5708`) itself and wraps to 800 without it. A *saved* 1920x1080
  is not checked again at startup.
- **Label:** "1920 x 1080" was cut off, so it is "1920x1080"; the settings
  screen picks its initial label separately (`0x0042b644`).
- **Message boxes** are children of an 800x600 container at (0,0) and
  therefore appear in the upper left at 1920, as at 1024. An open box moves
  into the 800x600 menu, so centering it would push it off-screen there.

## Mode switch for widths other than 1024 (2026-11-25)

The gameplay transition at `0x00484149` called
`initialize_graphics_resolution(1024, 768, 16)` only when the saved width was
1024. With 1920 the display stayed in the 800x600 menu mode while the layout
already used 1920, and `0x00433ad0` copied a 1728x1080 map region into the
800-pixel frame buffer (crash at `0x00433ba5`, game start at 1920x1080).
`apply_mode_switch_fix` (`tools/patch_resolution.py`, used by both patchers)
turns the checks at `0x00484158`/`0x00484173`/`0x004298d6` into
`width != 800` and passes the saved width/height. Result under Proton: the
engine lays out 1920x1080 natively like 1024x768 (more visible world, side
panel at the right edge, no scaling); mouse clicks hit 1:1.

## Code caves and the Windows loader (2026-11-25)

All caves (`0x004a4690`, `0x004a4800`) lie in the zero padding
after the end of `.text` (VirtualSize `0xa368a`, so `.text` ends at
`0x004a468a`; raw size `0xa4000`). Windows maps a section only up to its
VirtualSize and zero-fills the rest of the page, so the hooks would have
jumped into zeros on real Windows. Wine maps whole file pages, which is why
the Wine smoke tests passed. Both patchers now raise the `.text` VirtualSize
to cover the caves; SizeOfImage does not change because `.text`
still ends before `.rdata` at `0x004a5000`. `tools/selftest.py` checks this.

## 16:10: 1680x1050 and 1920x1200 (2026-11-25)

The cycle is table-driven now (`MODES` in `tools/patch_resolution.py`; table,
cycle and label hooks share the cave `0x004a4690`). The current mode is found
by width **and** height because 1920 occurs twice. Added modes missing from the
enumerated list are skipped. The panel repeats up to 156 rows as often as
needed: 156+126 at 1050, 156+156 at 1080, 156+156+120 at 1200 rows.

## Remaining work

Windows itself is untested, including whether its DirectDraw offers the added
modes at 16 bit. Multiplayer at 1920x1080 is untested.

## 1280x720, 2560x1440 and 3840x2160 (2026-11-25)

Added to `MODES` only. Run under Proton (Xvfb) for 130 s each into the first
tutorial mission, 3840x2160 also with UI scale and zoom 300 %: the panel reaches
the bottom without seams. At 100 % more than the whole first map is visible at
3840x2160, and the panel is tiny; use `anvid.dll`. Speed was not measured on a
real display.
