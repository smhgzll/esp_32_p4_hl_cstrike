# Tests of the LCD-7B build

**On the board, Half-Life runs: see [below](#first-session-on-the-board) for what was tried and the measured frame times.**
The other tests ran on 24 December 2026 in the
[PC simulation](../../half-life/simulator/README.md): the firmware's own sources, compiled for 32-bit x86, with ESP-IDF's
memory allocator and exactly the memory the firmware leaves free. It shows crashes, wrong pictures and what doesn't fit.
It cannot show speed, and the drivers are not part of it.

The servers were Valve's Half-Life Dedicated Server (build 10211, `sv_lan 1`) and the Xash3D server, on the same PC in a
separate network.

## Results

| Test | Result |
|---|---|
| Build from a fresh clone with the commands in the guide | PASS |
| The 4.3-inch build still compiles | PASS |
| The T-Display build | not rebuilt |
| Campaign: new game, level change, save, load | PASS |
| All 125 Half-Life maps load | 124 PASS, `rocket_frenzy` doesn't fit |
| Deathmatch on Valve's server, protocol 48 | PASS |
| Deathmatch on a Xash3D server, protocol 49 | PASS |
| Counter-Strike on Valve's server: join, team, class, buy, shoot | PASS |
| 25 Counter-Strike and 16 deathmatch maps joined on Valve's server | PASS, except `rocket_frenzy` |
| Two boards on one Counter-Strike server, one playing, one watching | PASS |
| The server changes the map | PASS |
| The server changes the map and its "reconnect" is lost (10 % loss, 70 changes) | PASS, the client notices after 3 s and rejoins |
| All 25 Counter-Strike maps, one after the other, in one session with random play | PASS; at worst 0.1 MB free, `cs_havana` and `de_chateau` reload textures |
| 21 deathmatch maps in one session with random play | PASS; at worst 0.6 MB free |
| Nine boards on one Counter-Strike server, eight different player models | PASS, 7 MB free |
| Random play on 18 maps with the address sanitizer | PASS, no errors |
| Counter-Strike for 12 minutes, 6 maps, 80 ms ping, 3 % loss each way, one outage of 12 s | PASS; at worst 4.3 MB free |
| Deathmatch for 13 minutes, 8 maps, 60 ms ping, 2 % loss each way, one outage of 12 s | PASS; at worst 7.9 MB free |
| Spectator with the small second picture and the overview map | PASS |
| Lost connection: timeout, automatic reconnection | PASS |
| Server password, asked for in the menu | PASS |
| LAN list: Valve and Xash3D servers; each game shows only its own | PASS |
| Internet list for both games, with players and ping (live servers, queried only) | PASS |
| Address typed by hand, saved and shown after a restart | PASS |
| Map, texture file and sound downloaded over HTTP and from the server; files identical | PASS |
| Server that needs Steam: no broker, silent broker | PASS, refused with a message |
| Broker protocol, with a stand-in that sends no real ticket | PASS |
| Real Steam ticket | **not tested** |
| All seven picture sizes, changed in the menu, in the campaign and during a Counter-Strike game | PASS |
| Memory runs out | PASS, back to the menu with a message |
| Change between the games in the menu | PASS |
| Wi-Fi page: list, wrong password, join, remembered after a restart (simulated radio) | PASS |
| Mouse report decoder (`tests/test_hid_mouse.c`) | PASS |

## Multiplayer compatibility

| Server | Protocol | Login | Result |
|---|---|---|---|
| Xash3D, own network | 49 | none | joined and played |
| Xash3D, Internet | 49 | none | listed; not joined |
| Valve HLDS, Half-Life, `sv_lan 1` | 48 | none | joined and played |
| Valve HLDS, Counter-Strike 1.6, `sv_lan 1` | 48 | none | joined and played |
| ReHLDS, `sv_lan 1` | 48 | none | not tested; its source accepts the login the same way |
| Any GoldSrc server, `sv_lan 0` | 48 | Steam ticket through the broker | not tested |
| VAC-secured server | 48 | Steam ticket | not tested, probably refused |
| Servers of the older versions (protocols 45, 46) | 45, 46 | | in the engine, not tested |

The client tells the truth about itself: its name starts with `[Xash3D]` and it reports its own version. Some servers kick
clients that are not Valve's. This port does nothing to avoid that.

## The card tool

`tools/sd_card.py` was tested with `tools/test_sd_card.py` and on a 2 GB FAT16 image with 3,528 made-up files (519 MB):
interrupted and continued, card up to date, refused, too little space; afterwards all files were equal, `fsck.fat` had no
complaints and a file that was on the card before was still there. On 24 December 2026 it copied Half-Life from Steam
(4,236 files, 485 MB) to a real 2 GB card in 1 min 43 s. Counter-Strike has not been copied yet.

## First session on the board

**24 December 2026, commit 5852ff4:** flashed at 921600 baud, all hashes verified. The serial log shows chip v3.2, 32 MB
PSRAM at 250 MHz with its memory test passed, 24,947 KB of it free, the panel driver started, the microSD mounted at
40 MHz, and after 1.8 s the message "No game files". That is as far as it goes without a game. The picture on the panel
was not checked. "Incorrect size of core dump image" in the log is left over from the previous firmware and harmless.

**The same day, with Half-Life on the card:** the first start crashed in a loop, because the engine's small blocks used up
the internal RAM reserved for drivers (fixed in fa64cea). Since then: main menu 3 s after power-on, keyboard and mouse
recognised, sound, `c1a0`, `c2a5` and `crossfire` load in 7 to 11 s and run; pictures read back over the serial console
look right. The list of networks stayed empty whenever 19 access points were in range, because an answer that long never
arrives from the ESP32-C6 (firmware 1.5.4); 13 did. Now the 12 strongest are asked for: 11 scans in a row worked.
Touch, saved games and a hub have not been tried.
Internal RAM without a network: 176 KB free, at least 81 KB, or 43 KB counting only memory for DMA.

**The same day, on a server:** the board joined the Wi-Fi network from the menu, but not Valve's server (HLDS 10211,
`sv_lan 1`) on a PC in the same network: every packet longer than 773 bytes was lost in the ESP32-C6, which had run out
of memory (see [HARDWARE.md](HARDWARE.md)). With smaller Wi-Fi buffers all sizes arrive (UDP 500 to 1472 bytes: 36 of 36;
ping with 1000, 1472 and 4000 bytes: 45 of 45), and the board joined `crossfire` in 9 s next to a player on the PC.
Over 56 s at 256x150: 43 to 58 FPS, longest frame 68 ms, ping 16 to 54 ms, no loss, 1.5 KB/s in and 1.8 KB/s out.
Free memory: 164 KB internal, 9.8 MB PSRAM. Joined with `connect` over the serial console.

**25 December 2026, the server changes the map:** from `crossfire` to `boot_camp` with both players in the game. The board
followed by itself and was playing again after 10 s, without a restart; free PSRAM was the same before and after
(8.0 MB). `boot_camp` ran at 34 to 35 FPS with no loss. Just before the change, `crossfire` was at 26 to 28 FPS:
drawing models took about 20 ms per frame there, against 5 ms in the first minute. One change only; a series of them, the LAN list, a lost
connection and more than two players have not been tried on the board.

**A crash in the menu, found and fixed:** the player setup page of the menu crashed the board on 24 December. The menu was
built with the original `cl_entity_t` (3000 bytes), the engine with the shortened one (1212 bytes), so filling in the
player model overwrote what lies behind it. The simulator crashed the same way. Since the fix all 36 pages that can be
opened by name work there in both games; on the board the page has not been opened again.

**25 December 2026, Counter-Strike 1.6:** copied from Steam with the card tool (1,149 files, 251 MB, 49 s). The board joined
`de_dust2` on Valve's server (HLDS 10211, `sv_lan 1`) on the PC and shows the team menu; the picture read back over the
serial console looks right. Alone on the server, before choosing a team: 19 to 23 FPS at 512x300, ping 45 to 87 ms, no
loss, 9.1 MB PSRAM free. **Loading took 36 s**, against 7 to 11 s for Half-Life maps (solved since, see below).

**25 December 2026, playing Counter-Strike:** the first real game on the board showed what the simulator had not been
asked about. All of this is fixed, flashed and checked in the simulator at 256x150, 400x240 and 512x300:

| Reported | Cause | Now |
|---|---|---|
| Number and letter keys do nothing, no team can be chosen | the engine binds no letters or digits, and the card tool leaves out the PC's `config.cfg` | a game without its own letter bindings takes them from its `gfx/shell/kb_def.lst` |
| No crosshair | the automatic size was made for 640 columns or more | larger on small pictures |
| Shadows not wanted | | `cl_shadows` is 0 by default |
| HUD parts overlap | HUD scaled for a wider picture | scaled to 512 columns in Counter-Strike, 320 in Half-Life; digits keep their shape when shrunk |
| Round timer | whole seconds | hundredths added |
| Scoreboard unreadable | columns made for 640 columns | full width and closer rows on small pictures, without the health and money columns |
| Buy menu does not fit | fixed line height | line height follows the length of the menu |
| Weapons look bent | model corners were rounded to whole pixels | corners in 1/16 pixel, new triangle setup |

The memory-checked simulator ran three clients at these sizes through the menus and the scoreboard without an error.

Frame rates on the board, on Valve's server on the PC, during play and therefore not repeatable to the frame:

| Map | Picture | FPS |
|---|---|---|
| `de_dust2` | 256x150 | 30 to 37 |
| `de_dust2` | 400x240 | 17 to 29 |
| `de_airstrip` | 400x240 | 10 to 11 (2.5 before) |

**25 December 2026, evening, speed and loading:** everything below was measured on the board with Valve's server on the PC.

| | Before | Now |
|---|---|---|
| Joining `de_dust2` after a start | 35.9 s | 13.6 to 14.3 s |
| Joining it a second time | | 7.5 s |
| Reading the card for the first join, start included | 28.6 s, 101,009 reads | 7.2 s, 12,269 reads |
| `de_dust2`, team menu, 400x240 | 37.5 ms (26.6 FPS) | 23.8 ms (42 FPS) |
| the same, 256x150 | 22.5 ms (44.5 FPS) | 17.9 ms (56 FPS) |
| `de_dust2`, in play, pistol in hand, four team mates near, 400x240 | not measured | 32.3 ms (31 FPS) |
| the same, 256x150 | not measured | 22.1 ms (45 FPS) |
| `de_airstrip`, team menu, 400x240 (faster since, see below) | 10 to 11 FPS in play | 53 ms (19 FPS) |
| the same, 256x150 | not measured | 41.6 ms (24 FPS) |

In play the last change alone, the view test for models, took 256x150 from 27.2 to 22.1 ms and 400x240 from 37.9 to
32.3 ms.

What it was:

- **Loading.** FAT has no index, so opening a file reads its folder from the start. One start with one join looks at only
  246 different folder sectors, but 159,000 times. The sector cache was off while a map loaded, and folders pushed each
  other out of it. It is on all the time now (128 KB) and drops the sector used longest ago. The server also asks for a
  checksum and the bounds of every player model; each file was read again in 1 KB steps for the first and opened once per
  animation (about 110 times) for the second. Now it is read once. The answers are the same as before: 52 files compared.
- **Models nobody sees.** The software renderer has no view test for models (`R_CullModel` is defined as 0), and the
  Counter-Strike client does not ask for one when it draws players. 50 to 85 % of all models in the visible set were
  animated and lit for nothing.
- **The second core** now fills the triangles of models and the sky together with the first, draws the radar, and converts
  the finished picture for the display while the next one is drawn.
- **A stop of 45 ms every 5 seconds** came from the firmware's own timing lines on the serial console, with or without a
  PC connected. They are only written while `p4_statlog` is on. 250 frames in a row on `de_airstrip` (13 s) had none
  longer than 57 ms, at a mean of 53 ms.
- **The HUD** keeps its shrunken digits instead of shrinking them again in every frame. Its colours were too dark and too
  red, because the sum was made with 8 bits per pixel; now it has all 16.

Half-Life uses the same renderer. `c1a0` with a practice bot that walks about, so only roughly comparable with the table
below: 22.0 ms at 256x150, 37.4 ms at 400x240, 44.6 ms at 512x300.

Checked in the simulator with a build that also does everything the old way and compares: 0 different pixels in
9.7 million triangles; 0 visible pixels lost in about 460,000 view tests in eight maps, with rifles in hand. The
memory-checked build ran three Counter-Strike clients and five Half-Life maps without an error. The three maps with the
least memory to spare (`cs_havana`, `de_chateau`, `as_oilrig`) still fit.

**Players seen for the first time** stopped the game while their models were read from the card. Measured on `de_dust2`
at 256x150, the moment the board joins a team with four players of four different models, 249 frames:

| | Before | After |
|---|---|---|
| Longest frames | 223, 106, 72 ms | 44, 37, 29 ms |
| Joining the map | 13.6 s | 15.7 s |
| Free PSRAM in play | 9.5 MB | 3 MB |

(The list also has one frame of 64 to 65 ms in both runs. That is the timing log itself, which was on to see the reads.)

Models and HUD pictures that a map is likely to need are now read before its first picture, for at most 2 s and only
while 3 MB stay free: digits and radar, the models of connected players, the other player models, weapons in hands, then
icons and weapons on the ground. What nobody has used yet is the first to go when memory gets short. On `cs_havana`,
the tightest map, there is room for 4 of them.

This also uncovered a fault in the cache: the counter for "used longest ago" never left 0, so short memory could throw
out any model, even the one in hand, which was then read again in every frame. Corrected.

**The menu at small picture sizes** ran into itself: its letters have a smallest size, its layout shrinks with the
picture. It is now drawn at 512x300 on top of the enlarged picture of the game, whatever size the game has, and the
display goes back to the game's size when the menu closes. While a map loads the memory is given back. Also:

- hints and names are light grey instead of dark blue, and no longer cut off;
- no gyroscope, vibration and voice settings, the board and the firmware have none of them;
- the pages for advanced controls, input devices, joystick and player are laid out for the wider letters.

Seen in the simulator: 21 pages in both games, opened in play, with key, mouse and touch, a change of the picture size
from inside, and loading a map from there; the memory-checked build found nothing. On the board, `de_airstrip`:

| | Game | Menu open |
|---|---|---|
| 256x150 | 40.9 ms | 59.5 ms |
| 400x240 | 52.3 ms | 69.5 ms |

**Trees that nobody saw, and walls that were drawn for nothing.** `de_airstrip` has 67 trees and bushes as models and 125
fences, scaffolds and plants as parts of the map, all marked "with holes".

- Models that are not drawn as solid were missing altogether: their corners all landed on the zero point of the map. One
  of this port's own speed-ups did that, by a text replacement that no longer matched and did not say so; now the build
  stops in that case. Trees, fading bodies and the hologram that explains the training course (`t0a0`) are back.
- Trees and bushes are drawn the way players are, on both cores, with holes, light and depth.
- Parts of the map and their single faces are skipped when they are behind a wall, and large ones are drawn on both cores.

| `de_airstrip`, same view of the team menu, board | Before, no trees | After, with trees |
|---|---|---|
| 400x240 | 53.1 ms (19 FPS) | 45.4 ms (22 FPS) |
| 256x150 | 41.4 ms (24 FPS) | 33.9 ms (29 FPS) |

Where players start, with a dozen trees around, it is 52 ms before and 55 ms after at 400x240, 39 ms both times at
256x150; the starting places differ by a few steps.

Checked in the simulator by drawing each part the old way and the new way and comparing every pixel, on `de_airstrip`,
`cs_havana`, `de_torn`, `cs_estate`, `cs_office` and `cs_assault`: no pixel of a skipped face was visible. About one in a
thousand parts of `de_airstrip` differs in a row of 10 to 60 pixels, where two of its faces that are in view touch: which of
them wins there was a matter of chance before, too. Hidden models: 1,800 skipped, none visible. The memory-checked build
found nothing.

**Tried on the board without touching it**, over the serial console:

| | Result |
|---|---|
| Three map changes in a row (`de_dust`, `cs_assault`, `cs_office`) | followed each time |
| LAN list | lists the PC's server with map, players and ping |
| Player setup page | opens, with name and spray |
| Half-Life, `c1a0`: save, walk away, load | back at the saved place, to the unit; loading takes 3 s |
| Server silent for 25 and for 45 s | the game waits and goes on |
| Server silent for 72 s | "timed out" after a minute, one try every 3 s, back in the game about 15 s after the server |

The last one failed at first: the board was connected again, but waited for the map for ever. Valve's server confirms the
first message of a client that it still knows from before, and does not answer it; the board's goodbye had been lost
with everything else. The board now notices that after 3 s, says goodbye on the new connection and joins again. It also
tries for two minutes instead of 15 s to get back into a lost game. In the simulator, silences of 14, 20, 26 and 50 s with
a time limit of 10 s: stuck in every try before, back in the game in every try now.

The text of the game (team menu, HUD) is no longer drawn under the menu, the two ran into each other. The filters
below the server list have room for their names. The team menu's view of `de_airstrip` at 400x240 now takes 45.2 ms, and
61.1 ms with the menu open (69.5 before).

**Both cores busy (26 December).** The second core used to draw beside the game, now it draws behind it: walls, sky,
models and HUD become pieces in a line, and the game goes on to the next picture. Mean frame times on the board, in play
with four team mates, standing at the start and looking the same way each time:

| | `de_airstrip` 400x240 | 256x150 | `de_dust2` 400x240 | 256x150 |
|---|---|---|---|---|
| Before (90243d4) | 57.0 ms | 39.2 ms | 32.2 ms | 22.4 ms |
| A line of pieces (35990fe) | 52.5 ms | 36.2 ms | 31.1 ms | 21.0 ms |
| Two pictures overlap (9b1fd3e) | 47.0 ms | 33.0 ms | 27.7 ms | 19.5 ms |
| Skins of models as bytes with a palette | 46.1 ms | 32.4 ms | 27.5 ms | 19.7 ms |
| Drawn in the panel's own colors | 46.0 ms | 32.4 ms | 25.8 ms | 19.5 ms |
| Drawn on the display's own frame | 44.2 ms | 31.5 ms | 24.3 ms | 19.0 ms |
| Walls handed over while the edges are scanned | 41.4 ms | 30.9 ms | 23.8 ms | 19.0 ms |
| No sleep in every frame, smaller skins far away, fewer bands | 40.3 ms | 30.0 ms | 23.3 ms | 18.4 ms |
| Bones turned with less arithmetic | **40.5 ms (25 FPS)** | **30.1 ms (33 FPS)** | **23.0 ms (43 FPS)** | **18.0 ms (56 FPS)** |

- Skins of models are stored as one byte per texel with 256 colours of their own, and a table of lit colours replaces the
  lookups per pixel. That is 2 % on `de_airstrip` and nothing measurable on `de_dust2`: the time goes into waiting for
  texels and depths, not into arithmetic. It stays because of the memory: 0.2 MB more free PSRAM on `de_airstrip`, 0.4 MB
  on `de_dust2`. Against the averaged texels, a skin made smaller is off by 1.4 to 3.0 of 255 (root mean square).
- The message of commit 35990fe says 28.1 and 18.9 ms for `de_dust2`. That is wrong: the view had turned between the runs.
- What it took: a second depth buffer, so that the walls of the next picture are found while the models of the last one are
  still drawn (given back when memory runs out); see-through HUD pictures and the HUD's triangles in the line, because one
  of them made the game wait for the whole picture; reading ahead by the second-level cache (`p4_ahead 0` turns it off).
- The second core is now idle 6 % of the time on `de_airstrip` (21 % before) and 0 % on `de_dust2` (11 %). Larger buffers
  between the cores bring that to 0 % too, but no shorter frame (47.4 ms). From here on only less work helps.
- The renderer kept red, green and blue in its own order of bits, which every pixel had to leave on its way to the panel.
  It now draws in RGB565, and the finished picture is handed to the display instead of being copied. What is solid has the
  same color to the bit (all 65536 colors at 32 levels of light compared). Blends used the upper eight bits of a color and
  now use all: see-through colors are off by 3.3 of 255 instead of 28, added ones by nothing instead of 22 (root mean
  square), so glass, smoke and the radar look smoother than before.
- The engine slept for a tick in every frame to feed the watchdog, which cost up to 1 ms. It now does so twice a second.
- Behind each skin lie copies of half and a quarter of its size (a third more memory for skins). A triangle that would
  skip over texels takes the smaller copy: 0.3 ms on `de_airstrip`. Three bands of the picture instead of six: 0.25 ms,
  because a triangle that crosses a border is prepared twice.
- Bones: sine and cosine are computed together (off by 9e-8 at most) and close poses are blended with a series (off by
  1.4e-6 at most). The gain is 0.3 to 0.4 ms on `de_dust2` and not measurable on `de_airstrip`.
- What the time goes into, counted on `de_airstrip` at 400x240: 26 400 lines of data and 4 600 of code are read from PSRAM
  per frame. A line of 128 bytes takes 176 to 214 cycles, and while one core waits for it, the other one is held up too
  when it needs the same bank of the first-level cache. So texels and depths that are not read help more than faster
  arithmetic.
- Tried and not used: writing the walls' depths on the second core (within 0.8 ms either way), coarser wall textures (1 % for
  blurrier walls), the tightly coupled memory for tables (3 cycles per access, slower than the first-level cache).
- 512 KB of second-level cache instead of 256: about 6 % on `c1a0`, and no internal memory left for Wi-Fi. Not used.

Checked in the simulator with a view that turns in every frame and a second core that is slow at random moments: every
picture is the same as one drawn on one core (`c1a0`, `crossfire`, `c2a5`, `boot_camp`, `c1a1a`). A version with a fault
put in on purpose is noticed. Menus, HUD and scoreboard of Counter-Strike look right. The memory-checked build and joining
a map again ran without a fault, also for the version with skins as bytes; with those, drawing with and without the table
of lit colours gives the same picture. `cs_havana`, a map with little memory, with seven changes of the picture size and
the menu opened in between: no fault, at least 2.2 MB PSRAM free.

A public Xash3D server for Counter-Strike was joined from the board over the Internet (26 December, by the user). It
forbade the mouse, and the mouse stayed off afterwards. In the simulator, with a server that has `sv_allow_mouse 0`: the
refusal is shown in a box, the touch controls appear once the mouse is off, the mouse then does nothing in the game but
still works in the menu, and it comes back on the way to another server.

A hub works since 26 December: a keyboard on the second hub of a chain and a mouse on the first, both found at the start.
Before that, the setting for full speed was written while the USB controller was not yet a host, and got lost.

After the user had played (26 December), four complaints. All four were changed, checked in the simulator and are on the
board:

- **Weapons.** Every weapon held in the right hand is the left-handed model mirrored, and the software renderer did not
  turn the winding of its triangles: one saw the inside, dark and with holes, worst on the FAMAS and the Galil. Now each
  weapon was pictured in the hand, also the shield, the bomb, the knife and the grenades, and is whole. Two lists were too
  short for the largest models (`loader.mdl`, `garg.mdl`).
- **Dark players.** The world is a third brighter, as in GoldSrc. Players get at least 70 % light (`p4_playerlight`) and a
  tint: terrorists orange, counter-terrorists blue (`p4_teamcolors`). Both are in Options, Board.
- **Smoke.** The puffs of a smoke grenade were many large see-through pictures on top of each other. They are now
  collected into one cloud, calculated at every fourth pixel and mixed with the picture once (`ref_soft_smoke.h`). It is
  about as dense as before, without the green steps between the puffs, and hides a player as before. The first version
  never ran: it asked for a picture with a palette, and the puff has none. The comparison in the simulator had shown the
  same old drawing twice; the measurement on the board gave it away.
- **Crosshair.** Options, Crosshair (Counter-Strike only): shape, colour, thickness, length, gap, outline, with a preview.
  The client's own crosshair came out gray, since triangles in 2D have no colour here; white quads are now filled
  rectangles, which the dots of the radar use too (no moving teammate was pictured on it).

The memory-checked build ran the smoke, the crosshair, joining a map three times, `c1a0` and `c2a5` without a fault. The
pictures drawn in the line of pieces and at once are the same (`c1a0`, `crossfire`, `c2a5`, `boot_camp`; `c1a2` differed
once in 72 pixels of a fading HUD number and was the same in two repeats), also with the view that turns in every frame.
All of this was repeated with the smoke that really runs, and `c1a2` was the same too.

Smoke on the board, `de_dust2`, alone, one grenade, same place and direction (`cache/board-tools/bsmoke.sh`), mean frame
time in ms over 50 or 60 frames. 16.6 ms is the limit of 60 FPS:

| | 400x240 before | 400x240 now | 256x150 before | 256x150 now |
|---|---|---|---|---|
| no smoke | 22.4 | 22.6 | 16.6 | 16.6 |
| cloud ahead | 34.1 | 24.7 | 20.0 | 17.6 |
| inside the cloud | 85.1 | 38.6 | 39.5 | 22.0 |

In play with four team mates the times are as before these changes: `de_dust2` 23.2 and 18.3 ms, `de_airstrip` 40.8 and
30.0 ms at 400x240 and 256x150.

While measuring, the board restarted when it joined a server with no mouse connected. The linker had taken the unpacker for
PNG pictures from the chip's ROM, an older version with a larger state, which wrote past the engine's. The touch buttons are
PNG pictures, so every start of the touch controls was at risk. The engine now uses its own, and the build fails if a
function of the engine has the name of one in the ROM (`half-life/check_rom_symbols.py`).

The touch buttons of Counter-Strike could not be seen: their pictures belong to the client, not to the game, and were
not on the card. `tools/sd_card.py` now packs them. Menus had no number buttons outside Android; they appear now when
touch is on. In the simulator, a team, a class and a rifle were chosen by touch alone. The card in the board does not have
the pictures yet.

**Open, in this order:**

1. Less work per frame. Both cores are nearly full and the rest is spread out, so each step brings about 1 %: triangles of
   a few pixels, the network's send path, bones of distant players.
2. Not tried on the board: touch, plugging devices into a hub during a game, switching the board off between saving and
   loading, a full server, the Steam broker.

Needs the board, a card with your own game files, a keyboard and a mouse. Save the present firmware first (see the
[guide](README.md#build)). Do the steps in this order and stop at the first one that fails; keep the serial log.

| | Step | Expected |
|---|---|---|
| 1 | Flash, start without a card | "No SD card" on the panel, not mirrored, right colours |
| 2 | Insert the card | main menu within a minute |
| 3 | Touch the four corners of the menu | the pointer follows the finger |
| 4 | Keyboard alone, mouse alone | both work in the menu |
| 5 | Keyboard and mouse through a hub | both work together; the log shows two devices |
| 6 | New game, `p4_stats 2` | picture, sound, frame rate; write the overlay down |
| 7 | Save, switch off, on, load | the saved game is there |
| 8 | `p4_bench 300` at each picture size, standing at the start of `c1a0` | frame times for the table below |
| 9 | Options, Wi-Fi | networks listed, joined, address shown (see the note on the ESP32-C6 in [HARDWARE.md](HARDWARE.md)) |
| 10 | LAN game with a Xash3D server on the PC, `crossfire` | listed and joined |
| 11 | The same with HLDS, `boot_camp` | listed and joined |
| 12 | Counter-Strike, `de_dust2`, then `de_dust`, `cs_assault`, `cs_office`, `fy_iceworld` | joined; ping and loss in the overlay |
| 13 | 30 minutes on a server with map changes | lowest PSRAM and internal RAM in the overlay stay above zero |
| 14 | Switch the router off for 20 seconds during a game | rejoins by itself |
| 15 | Steam broker with your own account | a server with `sv_lan 0` accepts the ticket |

`fy_iceworld` is not part of Counter-Strike; the server must have it.

| Picture size | `c1a0`, ms per frame | `de_dust2` with 1 player | `de_dust2` with 10 players |
|---|---|---|---|
| 200x120 | 29.3 (34 FPS), worst 87 | | |
| 256x150 | 34.5 (29 FPS), worst 75 | | |
| 320x192 | 41.8 (24 FPS), worst 85 | | |
| 400x240 | 51.6 (19 FPS), worst 95 | | |
| 512x300 | 68.2 (15 FPS), worst 123 | | |

Means of 200 frames (`p4_bench 200`) standing still, with one practice bot in the map. Also at 256x150: `c1a0` looking at a
near wall without the bot 25.5 ms (39 FPS), `crossfire` 23.9 ms (42 FPS), `c2a5` 30.1 ms with one stop of 1.2 s.

Things most likely to need work: internal RAM with Wi-Fi, USB and sound together; the USB port at full speed; the wait
for the card while Wi-Fi is busy.
