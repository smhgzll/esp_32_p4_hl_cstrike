# Hardware: Waveshare ESP32-P4-WIFI6-Touch-LCD-7B

Marks: **[board]** seen on this board with the P4-DOS firmware (18 December 2026), **[BSP]** from Waveshare's board
package or schematic, **[source]** from ESP-IDF 5.5.6, **[open]** not confirmed. Since 24 December
2026 this port runs on it too; what was tried is in [TESTS.md](TESTS.md#first-session-on-the-board).

| Part | Detail | |
|---|---|---|
| Chip | ESP32-P4 silicon v3.2, two RISC-V cores at 400 MHz, 768 KB internal RAM (256 KB of it is the L2 cache) | [board] |
| PSRAM | 32 MB, in the package, 250 MHz | [board] |
| Flash | 32 MB, QIO 80 MHz | [board] |
| Panel | EK79007, 1024x600, MIPI-DSI, 2 lanes at 1000 Mbit/s, about 60 Hz | [board] |
| Touch | GT911, 5 points, address 0x5D or 0x14 | [board] |
| Sound | ES8311 codec, speaker amplifier on GPIO53 | [BSP] |
| Wi-Fi | ESP32-C6 on SDIO, through esp_hosted. The board comes with 1.4.7 on the C6; the test board has the experimental 1.5.4 with Bluetooth audio since 28 November 2026 | [board] |
| Card | microSD, 4-bit, up to 40 MHz | [board] |
| Serial console | CH343 on the Type-C connector marked UART, 115200 baud | [board] |
| USB host | USB-A, 5 V always on | [BSP] |
| Ethernet, battery clock | none | [BSP] |

## Pins

| GPIO | Use |
|---|---|
| 7, 8 | I2C data, clock (touch, codec) |
| 9, 10, 12, 13 | I2S data out, word select, bit clock, master clock |
| 14-17, 18, 19 | SDIO D0-D3, clock, command (ESP32-C6, SDMMC slot 1) |
| 32 | backlight, active low, 5 kHz PWM |
| 33 | panel reset |
| 37, 38 | UART0 |
| 39-42, 43, 44 | microSD D0-D3, clock, command (SDMMC slot 0) |
| 45 | microSD supply, low = on |
| 53 | speaker amplifier |
| 54 | ESP32-C6 enable |

On-chip supplies: channel 3 gives the DSI interface 2.5 V, channel 4 the card and GPIO39-48 3.3 V.

## What the firmware works around

| Problem | What it does | |
|---|---|---|
| Card writes of several sectors hang ([esp-idf #19361](https://github.com/espressif/esp-idf/issues/19361)) | writes one sector at a time, about 210 KB/s; reads are not affected | [board] |
| Card and Wi-Fi share one controller | one lock around both, and the controller is never shut down | [board] |
| Behind a USB 2.0 hub, ESP-IDF refuses keyboards and mice | runs the USB port at full speed, where every hub works as a USB 1.1 hub | [board] |
| ESP-IDF resets the port of a hub before a device just plugged in is ready; the device then stays off | waits 150 ms first | [board], for devices attached at the start |
| The panel scales only in steps of 1/16 | picture sizes that fit exactly; the rest is black border | [source] |
| Silicon v3.x encodes vector instructions differently from v1.x | builds for v3.x only and uses no code made for v1.x | [source] |
| No battery clock | starts the clock at the newest saved game | [source] |

The C6 firmware and the host library must match. This port uses esp_hosted 1.4.7 and never writes to the C6. P4-DOS found
24 networks on the test board with the same version, and this port joins one and plays on a server **[board]**.

**The host chooses the C6's Wi-Fi buffers, and they come out of the C6's own memory.** On a board with PSRAM the default
is 16 fixed buffers each way, about 50 KB, which the C6 cannot spare with the 1.5.4 firmware: it then silently drops every
packet longer than 773 bytes (IP), and small pings still work. `start_radio()` in
[wifi_link.c](../../components/wifi_link/wifi_link.c) asks for the C6's own defaults instead. To check, `ping -s 1472`
the board from a PC **[board]**.

## Use of the chip

| | |
|---|---|
| Core 0 | game, prediction, network messages, sound mixing, visibility, edges and surfaces; its share of the parallel work |
| Core 1 | sound output and MP3, up to half of the world spans, model vertices and pixel conversion, display, TCP/IP, USB, Wi-Fi |
| PPA | scales the finished picture to the panel |
| DMA | panel, sound, card, Wi-Fi |
| PSRAM | code (copied from flash at the start), game data, picture and depth buffers |
| Internal RAM | stacks of time-critical tasks, driver buffers, small allocations |

The game and display side of this division comes from the base port; network, USB and Wi-Fi were added on core 1. Profile
it on the board before changing it: `p4_stats 2` and `p4_pcprofile` exist for that.

## Flash

| Partition | Address | Size | Content |
|---|---|---|---|
| nvs | 0x9000 | 24 KB | Wi-Fi network, chosen game |
| game | 0x10000 | 8 MB | firmware (2.8 MB used) |
| modules | 0x810000 | 6 MB | Half-Life client and server, Counter-Strike client (2.6 MB used) |
| coredump | 0xE10000 | 1 MB | the last crash, until it is copied to the card |
