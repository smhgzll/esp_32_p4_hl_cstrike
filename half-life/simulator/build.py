#!/usr/bin/env python3
"""Build the LCD-7B firmware's own sources for this PC, from a configured and built firmware folder.

Only the drivers and ESP-IDF are replaced (sim.c). The heap sizes come from the firmware image, so memory use
can be checked without the board. It says nothing about speed."""

from argparse import ArgumentParser
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import json
import os
import re
import shlex
import shutil
import struct
import subprocess
import sys

HERE = Path(__file__).resolve().parent
PORT = HERE.parent.parent
MACHINE = ["-m32", "-msse2", "-mfpmath=sse", "-funsigned-char", "-g", "-fno-omit-frame-pointer"]
WRAPS = ["-Wl,--wrap=" + name for name in ("malloc", "calloc", "realloc", "free")]
FILES = ["-Wl,--wrap=" + name for name in ("fopen", "opendir", "stat", "remove", "open")]
SKIP = {"display.c", "waveshare_lcd7b.c", "waveshare_p4_audio.c", "waveshare_p4_sd.c", "usb_input.c", "hid_mouse.c",
        "hid_gamepad.c", "wifi_link.c", "sdmmc_share.c"}


def memory_left(elf):
    """PSRAM and internal RAM the firmware image leaves for the heaps."""
    data = elf.read_bytes()
    offset, = struct.unpack_from("<I", data, 32)
    count, = struct.unpack_from("<H", data, 48)
    end, sram = 0, 0
    for i in range(count):
        _, _, flags, address, _, size = struct.unpack_from("<6I", data, offset + i * 40)
        if not flags & 2:
            continue
        if 0x4FF00000 <= address < 0x4FFC0000:
            sram += size
        elif 0x48000000 <= address < 0x4C000000:  # code and constants, which run from PSRAM, then .bss
            end = max(end, address + size - 0x48000000)
    page = 64 * 1024
    return 32 * 1024 * 1024 - (end + page - 1) // page * page, 512 * 1024 - sram


def main():
    cli = ArgumentParser(description=__doc__)
    cli.add_argument("firmware", type=Path, help="Build folder of the LCD-7B firmware")
    cli.add_argument("output", type=Path)
    cli.add_argument("--hlsdk", type=Path, default=PORT / "upstream/hlsdk-portable")
    cli.add_argument("--cs16", type=Path, default=PORT / "upstream/cs16-client")
    cli.add_argument("--idf", type=Path, default=Path(os.environ.get("IDF_PATH", Path.home() / "esp/esp-idf-v5.5.6")))
    cli.add_argument("--asan", action="store_true", help="AddressSanitizer for the engine's own code")
    args = cli.parse_args()
    out = args.output.resolve()
    firmware = args.firmware.resolve()
    (out / "obj").mkdir(parents=True, exist_ok=True)
    # The static library comes with a 32-bit capable gcc, the shared one is often a separate package.
    machine = MACHINE + (["-fsanitize=address", "-static-libasan"] if args.asan else [])

    commands = json.loads((firmware / "compile_commands.json").read_text())
    config = (firmware / "config/sdkconfig.h").read_text()
    stack = int(re.search(r"CONFIG_ESP_MAIN_TASK_STACK_SIZE (\d+)", config)[1])
    limit, reserve = (re.search(rf"CONFIG_SPIRAM_MALLOC_{name} (\d+)", config)[1]
                      for name in ("ALWAYSINTERNAL", "RESERVE_INTERNAL"))
    psram, sram = memory_left(next(firmware.glob("xash3d*.elf")))
    print(f"heaps on the board: {psram // 1024} KB of PSRAM, {sram // 1024} KB of internal RAM")

    # int32_t is a long on RV32 and an int here: the menu's port header must not declare both.
    menu, menu_pc = firmware / "esp-idf/mainui", out / "mainui"
    for path in menu.rglob("*"):
        if path.suffix in (".h", ".cpp"):
            text = re.sub(r"(?m)^.*CNumStr\(\s*u?int32_t.*\n", "", path.read_text())
            copy = menu_pc / path.relative_to(menu)
            copy.parent.mkdir(parents=True, exist_ok=True)
            if not copy.exists() or copy.read_text() != text:
                copy.write_text(text)

    jobs, engine = [], []
    for entry in commands:
        source = Path(entry["file"])
        words = shlex.split(entry["command"].replace(str(menu) + "/", str(menu_pc) + "/"))
        source = Path(str(source).replace(str(menu) + "/", str(menu_pc) + "/"))
        wanted = re.match(r"esp-idf/(main|mainui|ui_font)/", words[words.index("-o") + 1])
        words = ["-I" + str(menu_pc) if word == "-I" + str(menu) else word for word in words]
        if not wanted or source.name in SKIP or source.suffix not in (".c", ".cpp"):
            continue
        keep = ["-include", "signal.h"]
        for i, word in enumerate(words):
            if word.startswith("-D") or word.startswith("-std="):
                keep.append(word)
            elif word.startswith("-I") and "/esp-idf-v" not in word and "managed_components" not in word:
                keep.append(word)
            elif word == "-include":
                keep += [word, words[i + 1]]
        obj = out / "obj" / (re.sub(r"[^A-Za-z0-9_.]", "_", str(source.relative_to(source.parents[2]))) + ".o")
        # The simulator's headers replace ESP-IDF's and the import table of the RV32 modules.
        compiler = "g++" if source.suffix == ".cpp" else "gcc"
        jobs.append([compiler, *machine, "-O2", "-w", "-I" + str(HERE / "include"), *keep, "-c", str(source), "-o", str(obj)])
        if source.name == "host_lcd7b.c":
            engine = [word for word in keep if word[:2] in ("-D", "-I")]
    components = [PORT / "components" / name / "include" for name in
                  ("waveshare_lcd7b", "waveshare_p4_audio", "waveshare_p4_sd", "usb_input", "wifi_link", "ui_font")]
    for job in jobs:
        job[-4:-4] = ["-I" + str(path) for path in components] + [
            f"-DCONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL={limit}", f"-DCONFIG_SPIRAM_MALLOC_RESERVE_INTERNAL={reserve}"]
    tlsf = args.idf / "components/heap/tlsf"
    sizes = [f"-DSIM_PSRAM_BYTES={psram}", f"-DSIM_SRAM_BYTES={sram}", f"-DSIM_MAIN_STACK={stack}", "-DSIM_SRAM_DRIVERS=98304",
             f"-DSIM_ALWAYS_INTERNAL={limit}", f"-DSIM_RESERVE={reserve}"]
    own = [*machine, "-O2", "-Wall", "-I" + str(HERE / "include"), "-I" + str(tlsf / "include"), *engine,
           *("-I" + str(path) for path in components), *sizes]
    jobs += [["gcc", *own, "-c", str(HERE / "sim.c"), "-o", str(out / "obj/sim.o")],
             ["gcc", *machine, "-O2", "-I" + str(tlsf / "include"), "-c", str(tlsf / "tlsf.c"), "-o", str(out / "obj/tlsf.o")],
             ["g++", *machine, "-O2", "-c", str(HERE / "new.cpp"), "-o", str(out / "obj/new.o")]]

    def compile_one(job):
        obj, deps, command = Path(job[-1]), Path(job[-1] + ".d"), Path(job[-1] + ".cmd")
        if obj.exists() and deps.exists() and command.exists() and command.read_text() == shlex.join(job):
            made = obj.stat().st_mtime
            names = shlex.split(deps.read_text().replace("\\\n", " "))[1:]
            if all(os.path.exists(name) and os.path.getmtime(name) < made for name in [*names, __file__]):
                return job, None
        result = subprocess.run([*job, "-MD", "-MF", str(deps)], capture_output=True, text=True)
        command.write_text(shlex.join(job))
        return job, result

    failed = 0
    with ThreadPoolExecutor(max(2, (os.cpu_count() or 4) - 2)) as pool:
        for job, result in pool.map(compile_one, jobs):
            if result and result.returncode:
                failed += 1
                errors = [line for line in result.stderr.splitlines() if "error" in line]
                print(job[-3], *errors[:6], sep="\n  ")
    if failed:
        sys.exit(f"{failed} of {len(jobs)} files failed")

    # The renderer goes through the same source generator as on the board.
    build = next(line for line in (firmware / "build.ninja").read_text().splitlines()
                 if re.match(r"\s*(COMMAND|command) = .*compile_ref_soft\.py", line))
    words = shlex.split(build)
    words = words[next(i for i, word in enumerate(words) if word.endswith("compile_ref_soft.py")):]
    if "&&" in words:
        words = words[:words.index("&&")]
    options, skip = [], False
    for i, word in enumerate(words[3:]):
        if skip:
            skip = False
        elif word in ("--cc", "--ar", "--nm", "--objcopy"):
            skip = True
        else:
            options.append(word)
    renderer = subprocess.run([sys.executable, words[0], words[1], str(out / "renderer"), *options, "--cc", str(HERE / "cc32.sh"),
                               "--ar", "ar", "--nm", "nm", "--objcopy", "objcopy"], capture_output=True, text=True,
                              env={**os.environ, "SIM_CFLAGS": " ".join([*machine, "-w"])})
    if renderer.returncode:
        sys.exit(renderer.stderr[-3000:])
    archive = out / "renderer/libref_soft_private.a"
    # Generated names can repeat between folders; every object is linked directly.
    objects = sorted({job[-1] for job in jobs})
    assert len(objects) == len(jobs), "two sources share an object name"
    subprocess.run(["g++", *machine, "-rdynamic", *WRAPS, *FILES, "-Wl,--wrap=UI_LoadProgs", "-o", str(out / "xash-sim"), *objects,
                    str(archive), "-lm", "-ldl", "-lpthread"], check=True)

    # The same module sources as on the board, for x86.
    entry = PORT / "hlsdk"
    for name, tree, target, extra, options in (
        ("hl", args.hlsdk, "dlls", [], []),
        ("client", args.hlsdk, "cl_dll", ["freevgui/libvgui.a"], []),
        ("cs-client", args.cs16, "cl_dll", [], ["-DBUILD_SERVER=OFF", "-DBUILD_MAINUI=OFF", "-DBUILD_EXTRAS=OFF"]),
    ):
        folder = out / ("cs16" if name == "cs-client" else "hlsdk")
        if not (folder / "build.ninja").exists():
            subprocess.run(["cmake", "-S", str(tree), "-B", str(folder), "-G", "Ninja", "-Wno-dev",
                            f"-DCMAKE_TOOLCHAIN_FILE={HERE / 'host32.cmake'}", "-DCMAKE_BUILD_TYPE=MinSizeRel",
                            "-DCMAKE_POSITION_INDEPENDENT_CODE=ON", *options], check=True, stdout=subprocess.DEVNULL,
                           env={k: v for k, v in os.environ.items() if k not in ("CC", "CXX")})
        subprocess.run(["ninja", "-C", str(folder), *(["client"] if name == "cs-client" else [])], check=True, stdout=subprocess.DEVNULL)
        library = max((folder / target).glob("hl_*.a" if name == "hl" else "client_*.a"), key=lambda p: p.stat().st_mtime)
        version = [str(p) for p in folder.glob("game_shared/libvcs_info.a")]
        subprocess.run(["g++", *MACHINE, "-shared", "-fPIC", "-Wl,--hash-style=both", "-Wl,-Bsymbolic", *WRAPS,
                        "-o", str(out / f"{'server' if name == 'hl' else name}.so"),
                        "-Wl,--whole-archive", str(library), "-Wl,--no-whole-archive", *(str(folder / e) for e in extra), *version],
                       check=True)
    shutil.copyfile(firmware / "modules.bin", out / "modules.bin")
    print(f"{out / 'xash-sim'}: {len(jobs)} sources")


if __name__ == "__main__":
    main()
