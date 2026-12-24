#!/bin/bash
# Fetches the pinned upstream sources, applies this port's patches and builds the game modules for the
# LCD-7B firmware. Run it from an ESP-IDF 5.5.6 shell; running it again only redoes what is missing.
#   half-life/setup.sh [folder for the sources, default: upstream]
set -euo pipefail

port=$(cd "$(dirname "$0")/.." && pwd)
src=${1:-$port/upstream}
modules=$port/build-modules
mkdir -p "$src"
src=$(cd "$src" && pwd)

command -v riscv32-esp-elf-gcc >/dev/null || { echo "Run this from an ESP-IDF shell (. export.sh)" >&2; exit 1; }

# fetch <folder> <url> <commit> [submodule...]
fetch() {
    local dir=$src/$1 url=$2 commit=$3
    shift 3
    if [ ! -e "$dir/.git" ]; then
        git init -q "$dir"
        git -C "$dir" remote add origin "$url"
    fi
    if [ "$(git -C "$dir" rev-parse -q --verify HEAD || true)" != "$commit" ]; then
        git -C "$dir" fetch -q --depth 1 origin "$commit"
        git -C "$dir" checkout -q --detach FETCH_HEAD
    fi
    [ $# -eq 0 ] || git -C "$dir" submodule --quiet update --init --depth 1 "$@"
    echo "$dir: $commit"
}

# patch <folder> <patch file>: applied once
patch_tree() {
    local dir=$src/$1 file=$2
    if git -C "$dir" apply --ignore-whitespace --reverse --check "$file" 2>/dev/null; then return; fi
    git -C "$dir" apply --ignore-whitespace "$file" ||
        { echo "$dir has other changes, perhaps an older version of this patch. Delete the folder and run this again." >&2; exit 1; }
    echo "$dir: applied $(basename "$file")"
}

fetch xash3d https://github.com/FWGS/xash3d-fwgs 519608b769a895f5aa1a635c5a74ffda0761af2a \
    3rdparty/library_suffix 3rdparty/mainui 3rdparty/bzip2/bzip2 3rdparty/extras/xash-extras
git -C "$src/xash3d/3rdparty/mainui" submodule --quiet update --init --depth 1 miniutl
patch_tree xash3d "$port/half-life/xash3d-lcd7b.patch"

fetch hlsdk-portable https://github.com/FWGS/hlsdk-portable 89e83b92d561f5ceb11594c2f15e2e1519bc6c36 freevgui
patch_tree hlsdk-portable "$port/hlsdk/hlsdk-esp32.patch"
patch_tree hlsdk-portable/freevgui "$port/hlsdk/freevgui-esp32.patch"

fetch minimp3 https://github.com/lieff/minimp3 142823796ab8efa55e1bf11406028f3be77ecceb

fetch cs16-client https://github.com/FWGS/cs16-client 95d69f01dfb117605fe0d5e002f592247bf0875f \
    3rdparty/mainui_cpp
git -C "$src/cs16-client/3rdparty/mainui_cpp" submodule --quiet update --init --depth 1 miniutl
patch_tree cs16-client "$port/research/notes/cs16-client-esp32.patch"

configure() {
    local tree=$1 build=$2
    shift 2
    [ -e "$build/build.ninja" ] || cmake -S "$tree" -B "$build" -G Ninja -Wno-dev \
        -DCMAKE_TOOLCHAIN_FILE="$port/half-life/esp32p4-toolchain.cmake" -DCMAKE_BUILD_TYPE=MinSizeRel \
        -DCMAKE_POSITION_INDEPENDENT_CODE=ON -DLAKESHARK_ENTITY_HISTORY=32 "$@" > "$build.log" 2>&1 ||
        { tail -30 "$build.log"; exit 1; }
}
configure "$src/hlsdk-portable" "$port/build-hlsdk"
configure "$src/cs16-client" "$port/build-cs16" -DBUILD_SERVER=OFF -DBUILD_MAINUI=OFF -DBUILD_EXTRAS=OFF
ninja -C "$port/build-hlsdk"
ninja -C "$port/build-cs16" client
python3 "$port/half-life/link_hlsdk.py" "$src/hlsdk-portable" "$port/build-hlsdk" "$modules" \
    --cs-client "$port/build-cs16"

cat <<END

Ready. Build and flash the firmware:
  idf.py -C "$port/half-life/app" -B "$port/build-lcd7b" -DSDKCONFIG="$port/build-lcd7b/sdkconfig" \\
      -DLAKESHARK_XASH="$src/xash3d" -DLAKESHARK_HL_MODULES="$modules" -DLAKESHARK_MINIMP3_DIR="$src/minimp3" \\
      -DLAKESHARK_XASH_LCD7B=ON build
  idf.py -B "$port/build-lcd7b" -p PORT flash monitor
END
