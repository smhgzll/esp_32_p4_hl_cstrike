# Half-Life and Counter-Strike 1.6 on the Waveshare 7-inch board

Half-Life (campaign and deathmatch) and a Counter-Strike 1.6 client for the **Waveshare ESP32-P4-WIFI6-Touch-LCD-7B**.
Everything runs on the board: game, prediction, rendering, sound and input. It joins Xash3D and GoldSrc servers over
Wi-Fi.

> **State on 25 December 2026: Half-Life and Counter-Strike 1.6 run on the board and join servers on the local network
> over Wi-Fi.** `de_dust2` runs at about 45 FPS in the default size and 31 FPS at 400x240 with a few players near.
> The rest was tested on a PC with the firmware's own sources and the board's memory limits. [TESTS.md](TESTS.md) says
> what ran where, with the measured frame times.

## What you need

- The LCD-**7B** with ESP32-P4 silicon v3.x. The LCD-7 and LCD-7C have other panels and pins; this firmware does not
  support them. A v1.x chip needs a different build.
- A microSD card, FAT32 or exFAT (FAT16 on a 2 GB one), with an MBR partition table. The board cannot read GPT.
- Your own installation of Half-Life, and of Counter-Strike 1.6 if you want it. No game data is included.
- A USB keyboard and mouse. A hub works only if it accepts a full-speed (USB 1.1) connection, which USB 2.0 hubs do.
- A 5 V / 2 A supply.
- Linux with ESP-IDF 5.5.6 to build.

## Build

```sh
. ~/esp/esp-idf-v5.5.6/export.sh
half-life/setup.sh
```

This fetches the engine, the game code and the Counter-Strike client at pinned commits into `upstream/`, applies this
port's patches and builds the game modules. At the end it prints the two commands that build and flash the firmware:

```sh
r=$PWD
idf.py -C half-life/app -B "$r/build-lcd7b" -DSDKCONFIG="$r/build-lcd7b/sdkconfig" \
    -DLAKESHARK_XASH="$r/upstream/xash3d" -DLAKESHARK_HL_MODULES="$r/build-modules" \
    -DLAKESHARK_MINIMP3_DIR="$r/upstream/minimp3" -DLAKESHARK_XASH_LCD7B=ON build
idf.py -B "$r/build-lcd7b" -p PORT flash monitor
```

`PORT` is usually `/dev/ttyACM0` on Linux (the Type-C connector marked UART).

**Flashing replaces the firmware on the board, for example P4-DOS.** Save it first if you want it back:

```sh
esptool.py --chip esp32p4 -p PORT -b 921600 read_flash 0 0x2000000 backup.bin     # all 32 MB
esptool.py --chip esp32p4 -p PORT -b 921600 write_flash 0 backup.bin              # puts it back
```

If `setup.sh` was run with an older version of this repository, delete `upstream/`, `build-hlsdk/` and `build-cs16/`
first: a patch is applied only to an unchanged tree.

## The card

Install Half-Life, and Counter-Strike 1.6 if you want it, in Steam. Put the card in the reader of the PC and run:

```sh
python3 tools/sd_card.py
```

It finds both, shows what it will copy and asks before it writes. Then it copies the files, reads them back to check them
and unmounts the card. It writes only to a removable card, never formats it and never deletes a file on it. Run it again
after an interruption or a game update: only what is missing or has changed is copied. For games outside Steam, name the
folder that contains `valve` and `cstrike` with `--from`. It leaves out PC programs, videos, and the settings and saves of
the PC.

To do it by hand, copy the folders of your installation as below. Leave the files as they are, because servers compare
them with their own.

```text
games/
    valve/          the "valve" folder of Half-Life
    cstrike/        the "cstrike" folder of Counter-Strike 1.6
config/
    wifi.cfg        optional: a network to join, see below
    arguments.txt   optional: extra engine arguments, one per line
saves/              made by the game: settings, saved games, downloaded maps
logs/               made by the game: crash dumps
```

`valve/` and `cstrike/` may also sit in the root of the card. The game never writes to them.

The menu takes some of its pictures (check boxes, slider knobs, the keyboard on the screen) from `extras.pk3`. The
tool makes it from the files that `setup.sh` fetched. By hand, take it from any
[Xash3D FWGS](https://github.com/FWGS/xash3d-fwgs/releases) download and put it in `games/valve/`. Without
it these are missing or show as white boxes, but still work.

Counter-Strike has an `extras.pk3` of its own in `games/cstrike/`, with the pictures and menus of the touch controls. The
tool makes it from the client's files. Without it the touch buttons work but cannot be seen. A card filled before
26 December does not have it: run the tool again, it copies only what is missing.

The game modules are part of the firmware, so no `modules/` folder is needed.

## Play

| | |
|---|---|
| Keyboard, mouse | as on a PC; change keys in Options |
| Console | the key left of `1` |
| Touch | point and tap in the menu; in the game, buttons appear when no mouse or controller is connected |
| Controller | USB gamepads with a standard HID report |
| Counter-Strike menus | buying and team menus are numbered lists: press the number |
| Other game | *Change game* in the main menu, choose it, *Activate*; the board restarts into it |

**Options, Video modes** changes the picture size at once, also during a game:

| Size | On the panel | |
|---|---|---|
| 200x120 | 1000x600 | fastest |
| 256x144 | 1024x576 | |
| **256x150** | full screen | default |
| 320x192 | 1000x600 | |
| 400x240 | 1000x600 | Counter-Strike's display is easier to read from here up |
| 512x300 | full screen | |
| 1024x600 | full screen | for pictures; too slow to play |

**Options, Board** has the backlight, speaker volume, touch, keyboard layout (US or Turkish Q), the light on players and
their team colors, the performance overlay and the address of the Steam broker. Settings are saved one second after the
last change.

- **Light on players** (`p4_playerlight`, 70): the least light on players, so that they stand out in dark places. 0 is
  the light of the map alone. Players only, not the monsters of Half-Life.
- **Team colors** (`p4_teamcolors`, 1): terrorists get an orange tint, counter-terrorists a blue one.

**Options, Crosshair** (Counter-Strike only) changes the shape, color, thickness, length and gap of the crosshair and
gives it a black outline. The preview has about the size that the crosshair gets in the game. *Original* is the crosshair
of Counter-Strike itself.

## Wi-Fi

**Options, Wi-Fi** lists the networks; choose one and type its password. The board remembers it. Or put
`config/wifi.cfg` on the card:

```text
ssid=My network
password=my password
```

In the console: `wifi scan`, `wifi list`, `wifi join <name> [password]`, `wifi off`, `wifi forget`.

## Servers

**Multiplayer, Internet game** and **LAN game** list servers with name, map, players and ping. *Add* takes an address
you type and keeps it under *Favorites*; *History* has the servers you joined. A password is asked for when needed.
Each game lists only its own servers.

| Server | Can the board join? |
|---|---|
| Xash3D, LAN or Internet | yes |
| Half-Life or CS 1.6 server on your own network with `sv_lan 1` | yes |
| Any server that checks Steam accounts (most public ones) | only through the Steam broker, see below |
| Servers secured by VAC | not known; the board has no VAC module, so expect a refusal |

Some Xash3D servers are for players with a touch screen and refuse a mouse. The message box then leads to the page with
*Ignore mouse*: with it ticked, the touch controls appear and the server lets you in. The mouse comes back when you join
another server; to turn it on earlier, untick the box after leaving.

Maps you don't have are downloaded into `saves/<game>_downloads/`. From the game server itself this takes minutes, as
on a PC (about 25 KB/s); servers with a download address on the web (`http://`) are much faster. `https://` addresses
are not supported and fall back to the slow way.

To have a server on the PC found by *LAN game*, don't bind it to one address (`+ip`) and don't start HLDS with
`-nomaster`: the first hides it from broadcasts on Linux, the second stops it from answering queries.

If the connection is lost, the board tries to rejoin for two minutes (`cl_autoretry`, 3 times in a row by default; 0
switches it off).

### Steam login

Servers with `sv_lan 0` want a ticket from Steam. The board can't make one, and this port contains no ticket emulator.
A PC on your network can ask Steam for a real one, for your own account:

1. Run Steam on the PC, logged in to an account that owns the game.
2. Get [FWGS/steam-broker](https://github.com/FWGS/steam-broker) (Linux) and start it with the PC's network address, for
   example `192.168.1.10:27420`. The program has no licence file, so it can't be included here.
3. On the board: **Options, Board, Steam broker**, enter the same address.

The connection between board and broker is not encrypted and has no password. Allow only the board's address in the PC's
firewall. The PC does nothing but hand out the ticket.

A broker with a real account has **not** been tested yet.

## Performance overlay and logs

**Options, Board, Performance** or `p4_stats 1` (frame rate) and `p4_stats 2` (everything): frame rate, average and worst
frame time, load of both cores, internal RAM and PSRAM (free, lowest, largest block), models in memory, ping, loss,
traffic, and the time spent on world, models, sound, network, prediction, game code and display.

- `p4_statlog 5` copies the overlay to the serial console every 5 seconds (115200 baud).
- `p4_serial 1` draws everything on one core and `p4_ahead 0` stops the cache from reading ahead, both to compare.
- `p4_bench 300` times 300 frames, `p4_capture` sends a picture, `p4_pcprofile 1` and `0` show where core 0 spends time.
- After a crash the next start saves a dump as `logs/crash001.bin`:
  `esp-coredump info_corefile --core crash001.bin --core-format raw build-lcd7b/xash3d_lcd7b.elf`

## Known limits

- The Half-Life deathmatch map `rocket_frenzy` does not fit in memory.
- Large Counter-Strike maps (`cs_havana`, `de_torn`, `de_chateau`) use all the memory and reload some textures while you
  play.
- No voice chat. No local Counter-Strike server or bots.
- The buying and team menus are text, not the PC's panels.
- No Ethernet: the board has no connector for it.
- The clock starts at the date of the newest saved game, because the board has no battery clock.

More: [hardware](HARDWARE.md) · [tests and test plan](TESTS.md) · [research report](../../research/REPORT.md) ·
[licences](../../THIRD_PARTY.md) · [running the firmware on a PC](../../half-life/simulator/README.md)
