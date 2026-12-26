# Third-party code and licenses

The code in this repository is GPL-3.0 (see [LICENSE](LICENSE)) except for the parts below.

| Path | Origin | License |
|---|---|---|
| `hlsdk/hlsdk-esp32.patch`, `hlsdk/client_entry.cpp`, `hlsdk/server_entry.cpp` | Changes to and glue for [hlsdk-portable](https://github.com/FWGS/hlsdk-portable) (Half-Life 1 SDK) | Half-Life 1 SDK License, see [hlsdk/LICENSE](hlsdk/LICENSE). Free distribution only. |
| `hlsdk/freevgui-esp32.patch` | Change to FreeVGUI, a submodule of hlsdk-portable | BSD 3-Clause, see [hlsdk/LICENSE.freevgui](hlsdk/LICENSE.freevgui) |
| `components/e3d` | e3d, from [giltal's ESP32-P4 3D Engine](https://github.com/giltal/ESP32_P4_3D_Engine) | MIT, see [components/e3d/LICENSE](components/e3d/LICENSE) |
| `common/waveshare43_panel.inc` | ST7701 register table from the [Waveshare 4.3-inch BSP](https://github.com/waveshareteam/Waveshare-ESP32-components/tree/master/bsp/esp32_p4_wifi6_touch_lcd_4_3) | Apache-2.0, see [LICENSE.waveshare](LICENSE.waveshare) |
| `components/ui_font/ls_font_mono_*.c` | Bitmaps rendered from DejaVu Sans Mono | DejaVu Fonts License, see [components/ui_font/DEJAVU-LICENSE.txt](components/ui_font/DEJAVU-LICENSE.txt) |
| `components/wifi_link/sdmmc_share.c`, `components/usb_input/hid_gamepad.*`, parts of `components/waveshare_lcd7b` and `components/wifi_link` | P4-DOS | MIT, see [LICENSE.p4-dos](LICENSE.p4-dos) |
| `half-life/xash3d-lcd7b.patch` | Changes to Xash3D FWGS and its menu for the LCD-7B | GPL-3.0-or-later (menu: GPL-2.0-or-later), as the files it changes |
| `research/notes/cs16-client-esp32.patch` | Changes to cs16-client | as the files it changes, see below |

## Fetched at build time

These are not included here. The build uses your own checkouts at the commits
listed in [half-life/setup.sh](half-life/setup.sh) and [docs/other-boards.md](docs/other-boards.md).

| Project | License |
|---|---|
| [Xash3D FWGS](https://github.com/FWGS/xash3d-fwgs) | GPL-3.0-or-later |
| [hlsdk-portable](https://github.com/FWGS/hlsdk-portable) | Half-Life 1 SDK License |
| [minimp3](https://github.com/lieff/minimp3) | CC0-1.0 |
| ESP-IDF and Espressif components | Apache-2.0 |

For the LCD-7B, `half-life/setup.sh` also fetches or uses:

| Project | License |
|---|---|
| [cs16-client](https://github.com/FWGS/cs16-client) | GPL-2.0-or-later with a linking exception, and the Half-Life 1 SDK License; differs by file |
| mainui_cpp, inside both projects | GPL-2.0-or-later |
| [miniutl](https://github.com/FWGS/miniutl) | BSD 3-Clause |
| [bzip2](https://sourceware.org/bzip2/), a submodule of Xash3D | bzip2 license (BSD-style) |
| TLSF allocator from ESP-IDF, only in the PC simulator | BSD 3-Clause |

Not fetched and not included:

- [steam-broker](https://github.com/FWGS/steam-broker) has no license file, so it must not be passed on with this
  project. Players get it from its authors. It uses Valve's own `libsteam_api.so`.
- MultiEmulator, the ticket emulator that Xash3D normally builds in, is left out on purpose.
- `extras.pk3` comes with the Xash3D FWGS releases. `setup.sh` fetches its source,
  [xash-extras](https://github.com/FWGS/xash-extras), and `tools/sd_card.py` packs it onto the user's own card. The
  repository has no license file, so do not pass the packed file on with this project.

## Game data

No Valve game data is included or downloaded by the build. Half-Life maps, models, textures,
sounds and other content belong to Valve Corporation. Use your own copy of the game.

Firmware built from this repository links code under the Half-Life 1 SDK License. Distribute
such builds only free of charge, with the SDK license included.

Whether such a build may be passed on at all is not settled by the license texts: the engine is GPL-3.0, which allows no
further restrictions, while the SDK License allows only free distribution, and the linking exception of cs16-client names
Valve's engine, not Xash3D. The weapon code in cs16-client carries Valve's copyright but is not part of the SDK Valve
published. Building for yourself is not affected. Ask the authors before publishing binaries; publishing patches and
build instructions, as this repository does, avoids the question.
