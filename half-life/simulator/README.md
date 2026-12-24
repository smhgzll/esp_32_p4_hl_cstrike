# The LCD-7B firmware on a PC

Runs the firmware's own sources on Linux, with the memory of the board: same engine and renderer code, same
limits, ESP-IDF's heap allocator over exactly as much PSRAM and internal RAM as the linked firmware leaves free.
Good for finding what doesn't fit, what crashes and what looks wrong before flashing.

It says **nothing about speed**. The PC is many times faster, and the frame rates it prints mean nothing for the
board. Not simulated either: the drivers (panel, touch, codec, SD, USB, Wi-Fi), cache effects and power.
Pointers are 32 bits wide as on the board, but the code is x86, so stack use is only a rough guide.

## Build

Needs a finished firmware build (its `compile_commands.json` and `.elf` say what to compile and how much memory is
left), a 32-bit `gcc`/`g++` (`glibc-devel.i686`, `libstdc++-devel.i686`) and `bwrap`.

```sh
python3 half-life/simulator/build.py <firmware build folder> <output folder> --cs16 upstream/cs16-client
```

`--asan` adds the address sanitizer (needs `libasan-static.i686`). Run it again after each firmware build; only changed
files are compiled.

## Run

```sh
half-life/simulator/run.sh <output folder> <state folder> <games folder> [valve|cstrike] [engine arguments] < script
```

The games folder holds `valve/` and `cstrike/` from your own installation and is mounted read-only. Saves, settings
and pictures go to the state folder. Standard input is the serial console: each line is a console command, or

| Line | Does |
|---|---|
| `!wait 500` | waits, in ms |
| `!shot name` | saves the picture as `shots/name.ppm` |
| `!heap label` | prints free, lowest and largest free memory |
| `!tap 41`, `!key 41 1` | presses a key (USB usage number), or holds (1) and releases (0) it |
| `!mouse 10 -5`, `!button 0 1`, `!wheel 1` | moves the mouse, holds a button, turns the wheel |
| `!touch 512 300`, `!release` | touches the panel |
| `!quit` | ends the run |

Three Wi-Fi networks are simulated for the menu page: `simulator`, `A longer network name` (both with the password
`password`) and `Cafe` (open). They change what the page shows, not the PC's network: the game always uses that directly.
To keep a run off your network, start it in a network namespace.

Environment: `SIM_PSRAM` (bytes of PSRAM heap instead of the board's), `SIM_IP` (the address Wi-Fi reports),
`SIM_AUDIO` (writes the sound to a file), `SIM_NO_USB`, `SIM_BLOCKS` (see below).

An allocation that finds no room is reported with a backtrace; `addr2line -fe <output folder>/xash-sim <address>`
turns its addresses into source lines.

With `SIM_BLOCKS=65536` such a report also writes every block of the PSRAM heap to `shots/blocks<n>.txt`, with its size
and who allocated it, if the allocation was at least that many bytes. `!heap` writes the list as well. It answers what
splits the free memory.
