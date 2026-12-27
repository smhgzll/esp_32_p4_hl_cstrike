# Half-Life and Counter-Strike 1.6 on the ESP32-P4

Half-Life and a Counter-Strike 1.6 client, running natively on the Waveshare ESP32-P4-WIFI6-Touch-LCD-7B. Game code,
rendering, sound and input all run on the board. Nothing is streamed from a PC.

![Counter-Strike 1.6 on the board, watching a match on de_dust2, with a USB keyboard and mouse](gallery/de_dust2.jpg)

It is a port of [Xash3D FWGS](https://github.com/FWGS/xash3d-fwgs), based on
[SAMS0N1TE/esp32p4-xash3d](https://github.com/SAMS0N1TE/esp32p4-xash3d).

No game files are included. You need your own copy of Half-Life, and of Counter-Strike 1.6 to play it.

## What works

- Half-Life campaign, with saving and loading, and deathmatch
- Counter-Strike 1.6 as a client: teams, buying, scoreboard, chat
- Wi-Fi play with a server browser, on the local network and the Internet
- USB keyboard and mouse, also through a hub
- Sound through the board's speaker
- Picture sizes from 200x120 to 1024x600, scaled to the panel in hardware

Mean frame rate on the board, in Counter-Strike with four team mates nearby:

| Map | 256x150 | 400x240 |
|---|---|---|
| `de_dust2` | 55 FPS | 43 FPS |
| `de_airstrip` | 33 FPS | 25 FPS |

Inside the cloud of a smoke grenade it drops to 26 FPS at 400x240. A full server has not been measured.

## Limits

- Most public Counter-Strike servers check Steam accounts, and the board cannot log in to Steam. Xash3D servers and
  servers with `sv_lan 1` on your own network work. See [Servers](docs/lcd7b/README.md#servers).
- No voice chat, and no Counter-Strike server or bots on the board.
- Touch controls exist but are not tested on the board yet.
- Only the LCD-**7B** with ESP32-P4 silicon v3.x is supported.

## Build

On Linux, with ESP-IDF 5.5.6:

```sh
. ~/esp/esp-idf-v5.5.6/export.sh
half-life/setup.sh
```

This fetches the engine and the game code, applies the patches, builds the game modules and prints the two commands that
build and flash the firmware. Flashing replaces the firmware on the board.

## SD card

Install the games in Steam, put the card in the PC and run:

```sh
python3 tools/sd_card.py
```

It shows what it will copy and asks first. It does not format the card or delete files.

## Documentation

- [Guide](docs/lcd7b/README.md): build, card, controls, Wi-Fi, servers, settings
- [Hardware](docs/lcd7b/HARDWARE.md)
- [Tests and measurements](docs/lcd7b/TESTS.md)
- [Research report](research/REPORT.md)
- [Running the firmware on a PC](half-life/simulator/README.md)
- [Other boards](docs/other-boards.md), from the original project

## License

[GPL-3.0](LICENSE), except for the parts listed in [THIRD_PARTY.md](THIRD_PARTY.md). The game code builds on the
Half-Life 1 SDK, whose [license](hlsdk/LICENSE) allows only free distribution. Read THIRD_PARTY.md before you share a
built firmware.

Half-Life and Counter-Strike are trademarks of Valve Corporation, and the game imagery in the photo belongs to Valve. This
project is not affiliated with or endorsed by Valve.
