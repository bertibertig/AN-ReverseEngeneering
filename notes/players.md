# Six players, same race twice, 1024 maps (`net/players.c`, GOG and Flexbox)

Part of `annet.dll`; installed at load time when the code bytes match the
GOG `AN.exe` or the Flexbox `dvge.exe` (Gold 3.03: not installed). About 190 patches, checked first and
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

## Flexbox Gold Edition (2026-11-27)

- Addresses go through `AT()` (`common/addresses_flexbox.h`); patterns are
  ported (absolute values, rel32 targets, nation fields from 0x25c on +0x34).
  Places with other code are in `g_flexbox_code`; `FLEXBOX_ONLY + n` keys are
  places only this build has.
- Graphics: 0x44 per category instead of 0x3e. Cities: 20-byte list nodes
  (`add_city_flexbox`, three more values). Inventions: `ao.idb`/`dv.idb`.
- World size: the menu names the sizes (klein/mittel/groß = 7..9, with the
  add-on at least 8); 10 is named "riesig".
- **Start positions on add-on maps.** `find_positions` (0x491080) takes its
  own way when `world(0x4c0c4c)+0xa50 > 0` (0x49131c): it splits the land
  into regions (0x44cea0), and with more than three regions of at least 2000
  tiles collects candidates `{x, y, z}` in the list 0x4c0a68 (one in each of
  the three biggest, then up to nine random ones per region), otherwise (size
  7 only) candidates on the biggest region with a shrinking distance
  (300 -> 70). Then it takes the *first* three (0x4918b9, `mov edi,3`;
  0x402f30 is `begin()`). For more than three players, while it runs:
  0x491c4b/0x491f54 count to the number of players, and 0x4918b9 calls
  `draw_positions`, which keeps the first three and moves the candidate
  farthest from those taken (wrapping world) to the next place, until there is
  one per player. Fewer candidates, or the best one nearer than a tenth of the
  world's edge: it returns to 0x491f5f (the game's own failure) and a new map
  is made. Before this, players 4-6 could start on the same spot.
- Multiplayer test harness: every instance needs its own `interface.ic`. The
  game rewrites it at the start of a game with the graphics of its own race;
  a shared file gave the side panel of another race (with a white area).
- Tested (GE-Proton 11-12, Xvfb, 2026-11-27): 2 players (Addon ja, 1920x1080),
  6 players on groß (Addon nein/ja) and riesig (Addon ja): equal terrain on all,
  no DESYNC, six separate start positions. On riesig with six players the host
  once ended right after the map was made, without a crash log (1 of 3 runs).
