#!/bin/bash
# run.sh <simulator build> <state folder> <folder with valve/ and cstrike/> [game] [engine arguments...]
# Runs the simulated board with an SD card made of the state folder (saves, config, logs, pictures) and the
# game files (read-only). Stdin is the serial console, see README.md for the ! commands.
set -euo pipefail
sim=$(realpath "$1"); mkdir -p "$2"/{card/games,nvs,shots}; state=$(realpath "$2"); games=$(realpath "$3"); shift 3
game=${1:-valve}; [ $# -eq 0 ] || shift
printf %s "$game" > "$state/nvs/game"
mkdir -p "$state/card/config"
printf '%s\n' "$@" > "$state/card/config/arguments.txt"
binds=()
for folder in "$games"/*/; do
    name=$(basename "$folder")
    [ -e "$folder/liblist.gam" ] && binds+=(--ro-bind "$folder" "/sdcard/games/$name")
done
resolver=$(realpath -m /etc/resolv.conf) # often a link into /run
exec bwrap --ro-bind /usr /usr --symlink usr/lib /lib --symlink usr/lib64 /lib64 --symlink usr/bin /bin \
    --ro-bind /etc /etc --ro-bind-try "$resolver" "$resolver" --proc /proc --dev /dev --tmpfs /tmp --bind "$state" /state --ro-bind "$sim" /sim \
    --bind "$state/card" /sdcard "${binds[@]}" --chdir /state --die-with-parent \
    ${SIM_PSRAM:+--setenv SIM_PSRAM "$SIM_PSRAM"} ${SIM_BLOCKS:+--setenv SIM_BLOCKS "$SIM_BLOCKS"} --setenv SIM_NVS /state/nvs --setenv SIM_SHOTS /state/shots --setenv SIM_MODULES /sim/modules.bin \
    --setenv SIM_MODULES_PC /sim /sim/xash-sim
