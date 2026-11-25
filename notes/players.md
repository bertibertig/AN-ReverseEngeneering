# Six players, same race twice, 1024 maps (`net/players.c`, GOG only)

Part of `annet.dll`; installed at load time when the code bytes match the
GOG `AN.exe` (Gold 3.03: not installed). About 190 patches, checked first and
applied all or none; `AN-net.log` (trace on) says `six players: N patches`.
The network protocol number rises from 2 to 3 so old and new DLLs do not meet.

## Six players

- The game uses one number 0..2 for player, race and type category
  (`type+0xa0`). The type database (0x4b3900) has eight categories, 3..5 are
  unused. Slots 3..5 become "virtual races": copies of the type records of
  race `slot % 3` with the category set to the slot. Graphics are shared with
  the base race (hook at 0x483e7b, originals restored at 0x40ef85).
- Arrays with three entries get six: nation vector 0x4b38bc, 0x4b50c8,
  session records (`session+0x98`, 0x3c each, message 0xff02), relations,
  city lists, world data per player (`0x4b3924+0xb28+p*0x154`), loops `< 3`.
- Places that need the race (portraits, texts, inventions file, race paths)
  get `slot % 3`. The inventions file is opened shared, otherwise slots 3..5
  got few buildings.
- Diplomacy, trade and city panels show "player (race)" in multiplayer; the
  diplomacy heading moves below the buttons when there are more than two.
- Start positions: `find_positions` (0x485bff) needs one per player.

## 1024 x 1024 worlds

- The menu value is the exponent (7..9 = 128/256/512); 0x42d78e lets it go to
  10, 0x42d858 names it "1024". Tile keys (`y << exp | x`) and set keys
  (`y * 1024 + x`) already fit.
- Objects: the generator (0x485420) places them on a grid, so their number
  grows with the area. Measured on 1024 with most resources: about 10 000
  (two players) and 16 865 (six players), far below the 65 534 object ids
  (table 0x4b3954). The ten tries in 0x485770 are only start position
  candidates; six players on 1024 found 11.
- Savegame of a fresh 1024 world: 10.7 MB; loading gives the same objects.

## Tested (Proton, Xvfb, 2026-11-25)

- 2 players same race; 6 players (each race twice): lobby, start, cities,
  building, all city tabs, market, school, embassy/diplomacy incl. same race,
  trade route, one player dropping out (removed after 30 s, others go on).
- 1024: single player start, city founding, save and load; 2 and 6 players
  start with equal terrain and equal object tables on all instances.

Not tested: Windows, long matches, fights between six players, multiplayer
savegames, speed on a real display with six players on 1024.
