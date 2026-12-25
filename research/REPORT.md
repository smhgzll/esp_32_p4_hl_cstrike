# Half-Life and Counter-Strike 1.6 on the ESP32-P4: research report

24 December 2026. Target: Waveshare ESP32-P4-WIFI6-Touch-LCD-7B, 32 MB PSRAM.

## Result

- **Base chosen: [SAMS0N1TE/esp32p4-xash3d](https://github.com/SAMS0N1TE/esp32p4-xash3d).** It already runs the
  Half-Life campaign on an ESP32-P4 with sound and a software renderer that uses both cores. It has no networking, USB
  input or Counter-Strike; those were added here.
- **Multiplayer is feasible, and works in the PC simulation**: Half-Life deathmatch and Counter-Strike 1.6 against
  Valve's own server program (protocol 48), and deathmatch against Xash3D (protocol 49), within the board's memory.
- **Public servers that check Steam accounts are the main limit.** They need a genuine ticket, which only Steam on a PC
  can issue. The way for that exists (the Steam broker) but has not been tried with a real account.
- **Half-Life is playable on the board.** Measured on 24 December 2026: 29 to 42 frames per second at 256x150, 34 at
  200x120, 15 at 512x300, with display, sound and USB but no network ([numbers](../docs/lcd7b/TESTS.md#first-session-on-the-board)).
- **It plays on a real server over Wi-Fi.** On the same day the board joined Valve's server on a PC in the same network,
  with a second player: 43 to 58 frames per second on `crossfire` and no lost packets in the minute measured.
  On 25 December it played Counter-Strike 1.6 the same way: `de_dust2` with four team mates near at 45 frames per second
  at 256x150 and 31 at 400x240, after 14 s of loading ([numbers](../docs/lcd7b/TESTS.md#first-session-on-the-board)).

How sure a statement is: **source** = read in the code, **simulated** = ran on a PC with the firmware's sources and the
board's memory limits, **author** = published by someone else and not repeated, **estimate** = calculated.

## 1. Repositories studied

| Repository, commit | What it really contains | Licence | Use here |
|---|---|---|---|
| [SAMS0N1TE/esp32p4-xash3d](https://github.com/SAMS0N1TE/esp32p4-xash3d) 049133d | Xash3D patched at build time, Half-Life client and server as ELF modules, renderer on two cores, 4.3-inch board | GPL-3.0, SDK parts under the Half-Life 1 SDK licence | **base** |
| [FWGS/xash3d-fwgs](https://github.com/FWGS/xash3d-fwgs) 519608b7 | the engine: protocols 48 and 49, server browser, Steam broker client, software renderer | GPL-3.0-or-later | engine, pinned |
| [FWGS/hlsdk-portable](https://github.com/FWGS/hlsdk-portable) 89e83b92 | portable Half-Life client and server code | Half-Life 1 SDK licence | game code, pinned |
| [FWGS/cs16-client](https://github.com/FWGS/cs16-client) 95d69f0 | Counter-Strike client with weapon prediction; servers and bots are submodules | GPL-2.0-or-later with an exception, and SDK licence | CS client, pinned |
| [Velaron/cs16-client](https://github.com/Velaron/cs16-client) 95d69f0 | the same commit; development moved to FWGS | same | none |
| [espressif/esp32-quake](https://github.com/espressif/esp32-quake) fe81f28 | Quake 1 at 512x300, scaled exactly 2x by the PPA, on a 1024x600 panel | Apache-2.0, engine GPL-2.0 | the exact-scale idea |
| [alexkid77/ESP32_QUAKE2](https://github.com/alexkid77/ESP32_QUAKE2) fcbd56f | Quake 2 at 320x240; vector instructions only for copying memory | GPL-2.0-or-later; its copy routine has no licence | nothing copied |
| [maximqaxd/xash3d-fwgs_dc](https://github.com/maximqaxd/xash3d-fwgs_dc) 4f3d5905 | Dreamcast, 16 MB, hardware renderer; cuts client and server to one player | GPL-3.0-or-later | the idea of evicting models |
| [Crow-bar/xash3d-fwgs](https://github.com/Crow-bar/xash3d-fwgs), branch `psp`, cae351f | PSP, hardware renderer, last change 2022 | GPL-3.0-or-later | limits for comparison |
| [FWGS/steam-broker](https://github.com/FWGS/steam-broker) b716b381 | PC program that asks the logged-in Steam client for a ticket | **none stated** | used by the player, not shipped |

Neither Quake port draws triangles or spans on two cores or with vector instructions. The base is ahead of both, so
nothing was taken from their renderers.

### Why this base

| | esp32p4-xash3d | xash3d-fwgs directly | a Quake port |
|---|---|---|---|
| Runs Half-Life on this chip | yes (author) | no platform layer | no |
| Fits 32 MB | yes, campaign | no | needs a new engine |
| Loads game code on the chip | yes | needs a loader | no |
| Network protocols | in the source, switched off | complete | other games |
| Follows upstream | patches a pinned engine | is upstream | no |

## 2. What the base removed or changed, and what was done

| In the base (source) | Effect | Now |
|---|---|---|
| starts with `-noip`, no Wi-Fi code | no network at all | Wi-Fi through the ESP32-C6, sockets on |
| `XASH_LOW_MEMORY=2`: 4 packets of history, 32 entities per frame, names of 32 characters | breaks real servers; can overwrite memory | own profile 3 with a PC server's limits, 32 packets of history |
| send functions with 64 KB on the stack | the first packet would overflow the 72 KB stack | large buffers moved to PSRAM |
| bzip2 compiled out | error on the first compressed GoldSrc message | bzip2 back, with a smaller working block |
| ticket generator removed, empty ticket sent | servers refuse it | Steam broker, or a refusal the player can read |
| engine from November | lacks fixes for hostile servers | engine of 23 December |
| voice replaced by a stub | no voice chat | unchanged |
| only the `valve` folder | no Counter-Strike | both games, change in the menu |
| only gamepad sticks and touch | | USB keyboard, mouse and gamepad, touch |
| 480x800 panel turned by 90 degrees | | 1024x600 without turning, seven picture sizes |
| textures stored with 16 bits, everything loaded with the map | does not fit Counter-Strike maps | 8 bits as in the map file; models, sprites and textures loaded when used |
| light of the map in three colours | up to 2.5 MB, of which the renderer uses only the brightness | one byte per point |
| map files with up to 4 MB of textures read in one piece | the next map finds no such piece of free memory | only the headers are read; the pixels when they are drawn |
| the old map stays until the new one is loaded | a server that changes the map throws the player out | freed first |

Main places: `half-life/app/main/CMakeLists.txt` and `half-life/compile_ref_soft.py` (changes to the engine and
renderer), `half-life/xash3d-lcd7b.patch` (changes only for this board), `half-life/app/main/*_lcd7b.c` and `*_esp32.c`
(platform), `components/` (drivers). The 4.3-inch and T-Display builds keep the base's features.

Three faults of the upstream software renderer appeared in the long tests and are fixed here
(`half-life/compile_ref_soft.py`). They may interest the Xash3D project:

- `R_ScanEdges` also scans the rows above a small view, where the edges of the previous view still lie: crash with the
  spectator's second picture.
- `R_DrawSurfaceDecals` lets the height of a decal above its surface wrap around: crash after minutes of shooting.
- Where a view shows no part of the map, nothing is painted and the old picture stays.

Valve's server has a fault that this port works around. If a reliable message is on its way while the map changes, the
server counts its following "reconnect" as delivered even when that packet is lost, and never repeats it. The player then
stays in the old map for ever, because empty packets keep the connection alive. In a session with 3 % packet loss this
happened within the first five changes. The client now reconnects by itself when packets arrive but no game time for
3 seconds (`CL_ReadPackets` in `cl_main.c`).

## 3. Features

| Feature | State | Checked |
|---|---|---|
| Campaign, save, load, level changes | works | simulated; 124 of 125 maps load |
| Half-Life deathmatch, hosted or joined | works | simulated |
| Counter-Strike 1.6: teams, buying, weapons, scoreboard, chat, spectating | works, menus as numbered text | simulated, `de_dust2` and 24 other maps |
| Protocol 48 (GoldSrc), 49 (Xash3D) | works | simulated, against both servers |
| LAN list | Xash3D and GoldSrc servers | simulated |
| Internet list | from `xash.su`, both protocols | live, list and queries only |
| Server name, map, players, ping, password, rules, filters | works | simulated |
| Favourites, history, address entry, password entry | works | simulated |
| Timeout, automatic reconnection | works | simulated |
| Map downloads from the server and over `http://` | works | simulated |
| Steam login through the broker | protocol works | simulated with a stand-in, **not with Steam** |
| Steam Web API list | not built: needs the player's own key and HTTPS | |
| Seven picture sizes, changed while playing | works | simulated |
| USB keyboard, mouse, gamepad, hub | written | **not run**; mouse decoder tested on a PC |
| Touch controls | written | menu simulated, **not run** on the panel |
| Wi-Fi | written; the parts come from P4-DOS, where they ran on this board | joins a network and a server on the board |
| Sound with position | works | simulated up to the codec |
| Performance overlay, crash dumps | written | overlay simulated, dumps **not run** |
| Voice chat, local Counter-Strike server, bots | not built | |
| Ethernet | impossible: no connector or transceiver on the board | |
| Bluetooth gamepad | not built | |

Which servers can be joined is in the [test record](../docs/lcd7b/TESTS.md#multiplayer-compatibility).

## 4. Memory

PSRAM on the board: 32,768 KB. After the firmware image about 25,000 KB remain; the two picture buffers of the panel
take 2,400 KB of that. Free memory in the simulation, at 256x150:

| Situation | Free | Lowest |
|---|---|---|
| Half-Life menu | 14.9 MB | 14.4 MB |
| Campaign, `c1a0` | 8.3 MB | 8.2 MB |
| Deathmatch as a client, `crossfire` | 11.1 MB | 11.1 MB |
| Counter-Strike, `de_dust2` | 9.5 MB | 9.3 MB |
| Counter-Strike, 12 minutes with 6 maps | 6.9 to 10.2 MB | 4.3 MB |
| Deathmatch, 13 minutes with 8 maps | 8.6 to 12 MB | 7.9 MB |
| All 25 Counter-Strike maps in one session | 2.6 MB and more | 0.1 MB |
| 21 deathmatch maps in one session | 1.9 MB and more | 0.6 MB |
| Half-Life, `rocket_frenzy` | does not fit | |

Up to 1 MB more is free in an area for small blocks. Models and textures stay in memory until the room is needed, so
"lowest" near zero means that the cache was full, not that the game was about to stop. On the largest maps
(`cs_havana`, `de_chateau`, `as_oilrig`) not all textures in view fit; some are read from the card again while playing.

At 512x300 a map has about 1.3 MB less, at 1024x600 about 5 MB less.

What made it fit, by effect: loading models, sprites and textures only when they are drawn and evicting the unused ones;
no server module while joined to another server; textures with 8 bits; one byte of light per point; smaller fixed
tables. Blocks up to 2 KB have an area of their own, because they stay for a whole session and would split the memory
for the next map. If memory runs out anyway, the engine first drops what it can load again, then returns to the menu
with a message.

## 5. Speed

**This is the estimate from before the first session on the board.** The measured numbers are in
[TESTS.md](../docs/lcd7b/TESTS.md#first-session-on-the-board) and are better. The table scales the base author's 26.1 ms per frame (200x120, no display, sound
or network, with the local game server), and assumes that half of it depends on the number of pixels.

| Size | Estimate |
|---|---|
| 200x120 | 38 |
| 256x150 | 29 |
| 320x192 | 21 |
| 400x240 | 15 |
| 512x300 | 10 |

Display, sound, Wi-Fi and other players will lower this; joining a server instead of running one will raise it. So
20-30 frames per second at 256x150 seemed plausible. In the end the largest gains came from work done for nothing:
models outside the picture, digits shrunk again in every frame, one core waiting for the other. Not tried so far: depth
buffer in internal RAM and hot loops in internal RAM (`LAKESHARK_XASH_RENDER_IRAM`). Vector instructions come last: at
small sizes most of the time is not spent on pixels.

## 6. Limits that cannot be removed

| Requirement | Why not | Closest alternative |
|---|---|---|
| Join any public GoldSrc server | they ask Steam to confirm the account; Steam does not run on this chip | a real ticket from the player's PC through the broker |
| Join VAC-secured servers | the anti-cheat module exists only for PCs; faking it is excluded | servers without VAC; untested whether some accept the client |
| Valve's server list | `hl1master.steampowered.com` no longer exists | the list of the Xash3D project, LAN search, typed addresses |
| Ethernet | not on the board | Wi-Fi |
| Native 1024x600 at playable speed | 26 times the pixels of 200x120, without a GPU | 256x150 or 512x300, scaled exactly |

## 7. Open questions

1. Speed on the board with many players, and in Counter-Strike.
2. Keyboard and mouse together through a hub: the port runs at full speed for that, untested.
3. A real Steam ticket through the broker, and which public servers then accept the client.
4. Memory on full servers. Eight different player models at once leave 7 MB free on `de_dust2`; 32 players and servers
   with their own models were not tested.
5. Whether a binary that combines the GPL-3.0 engine with SDK-licensed game code may be passed on. The licences don't
   settle it; see [THIRD_PARTY.md](../THIRD_PARTY.md). Building for yourself is not affected.

## Notes with file and line references

- [Networking, protocols, Steam, discovery](notes/networking.md)
- [Rendering, memory, other ports, vector instructions](notes/rendering-memory.md)
- [Counter-Strike client](notes/cs16-client.md)

The notes were written before the port and describe the older engine commit 11ed246c. Where they say something is
missing, section 2 has the current state.
