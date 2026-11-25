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

## First patch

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

## UI scaling pass

`FUN_0048b500` is the shared final rectangle setter used by root screens,
containers, and most widgets. `tools/patch_widescreen.py` redirects that
function through a small wrapper which:

- Computes `min(screen_width / 800, screen_height / 600)` in fixed-point.
- Scales widget positions and dimensions using that factor.
- Applies the letterbox offset only to root containers.
- Keeps the original 4:3 aspect ratio in 16:9 modes.
- Gates scaling on the active gameplay session and active DirectDraw surface,
  leaving the main menu and in-game menu at 800x600.
- Defers the resolution initializer in the option callback; the selected
  dimensions are applied by the existing gameplay transition after the menu
  closes.
- Adds a dedicated `1920x1080` option label instead of reusing the existing
  non-800 label.
- Scales the derived rectangles used by the large game/background container,
  not only ordinary widget rectangles.
- Skips both scaling hooks when the gameplay session or active surface is not
  initialized, avoiding early-startup divide-by-zero/invalid-surface paths.

Fixed 2026-11-25: the background hook at `0x00421C4A` replaces exactly the
5 bytes `mov eax, esi; pop edi; pop esi; pop ebp` and the cave continues at
`0x00421C4F`. The hook used to be padded with two NOPs (7 bytes), which
overwrote `pop ebx` and the `fs:` prefix of the following
`mov fs:[0], ecx`. The constructor then returned with a shifted stack and
wrote to address 0: a crash (`c0000005` at `0x00421C51`) as soon as the
mission list or a map container was built, i.e. when starting any game. It
showed up on every platform; earlier tests only reached the main menu.
`tools/selftest.py` now checks that the code each cave returns to is
unchanged.

For 1920x1080, the logical 800x600 UI becomes 1440x1080 centered with 240
pixels of black space on each side. The generated artifact is
`patches/AN-widescreen-1920x1080.exe`.

The menu behavior is intentionally different: main-menu and in-game-menu
surfaces remain 800x600, while the selected mode is deferred until the
gameplay transition completes. Returning to a menu therefore restores the
original layout rather than moving menu controls into the widescreen area.

Startup now preserves the saved width and height loaded from `savegames\\an.cfg`
while still initializing the active menu surface at 800x600. The saved mode is
then reused by the gameplay transition instead of being overwritten by the
original startup defaults.

This is a centralized first UI pass. It does not yet verify every custom draw
path, movie surface, mouse-coordinate conversion, or game-world camera path.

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
panel at the right edge, no scaling); mouse clicks hit 1:1. The widescreen UI
scaler makes no visible difference in gameplay. Open: the side panel's
background art (frames, stone wall) is not drawn at 1920.

## Code caves and the Windows loader (2026-11-25)

All caves (`0x004a4690`, `0x004a4800`, `0x004a4a00`) lie in the zero padding
after the end of `.text` (VirtualSize `0xa368a`, so `.text` ends at
`0x004a468a`; raw size `0xa4000`). Windows maps a section only up to its
VirtualSize and zero-fills the rest of the page, so the hooks would have
jumped into zeros on real Windows. Wine maps whole file pages, which is why
the Wine smoke tests passed. Both patchers now raise the `.text` VirtualSize
to cover the caves (`0xa3b10`); SizeOfImage does not change because `.text`
still ends before `.rdata` at `0x004a5000`. `tools/selftest.py` checks this.

## Remaining work

This first patch adds the display mode and surface dimensions. It does not yet
rescale every legacy 800x600 user-interface coordinate or guarantee that every
DirectDraw implementation exposes a 1920x1080 16-bit mode. Testing under the
game runtime is required before treating widescreen rendering as complete.
