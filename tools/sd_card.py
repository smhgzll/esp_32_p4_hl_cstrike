#!/usr/bin/env python3
"""Copy your own Half-Life and Counter-Strike 1.6 to the microSD card for the LCD-7B.

Finds the games in Steam and the card in the reader, copies what is missing or has changed, reads it back to
check it, and unmounts the card. It only writes to a removable disk, never formats one and never deletes a file.
An interrupted copy continues when it is started again. For Linux.
"""
import argparse
from collections import deque
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
import os
import re
import subprocess
import sys
import tempfile
import time
import zipfile
from pathlib import Path

PORT = Path(__file__).resolve().parents[1]
# Files of the engine and of the Counter-Strike client that the games do not have: folders to pack, and which of their
# parts (None: all). Of two files with one name the last wins.
EXTRAS = {
    "valve": [(PORT / "upstream/xash3d/3rdparty/extras/xash-extras", None)],
    "cstrike": [(PORT / "upstream/cs16-client/3rdparty/cs16client-extras",
                 {"touch", "touch_default", "touch_presets", "userconfig.d", "media"}),
                (PORT / "half-life/touch-cstrike", None)],
}
MISSING = {"valve": "Some menu pictures", "cstrike": "The touch buttons in the game"}
STEAM_ID = {"valve": 70, "cstrike": 10}
TITLE = {"valve": "Half-Life", "cstrike": "Counter-Strike 1.6"}
# What an uninstalled game does not have: Steam leaves settings and saves behind.
NEEDED = {
    "valve": {"liblist.gam", "gfx.wad", "halflife.wad", "maps/c0a0.bsp"},
    "cstrike": {"liblist.gam", "cstrike.wad", "maps/de_dust2.bsp"},
}
# The firmware contains the game code and plays no videos. Settings and saves of the PC stay on the PC: they
# would replace the ones made for the board, which it keeps in saves/.
SKIP_SUFFIXES = {".dll", ".so", ".dylib", ".exe", ".avi"}
SKIP_FOLDERS = {"save", "logs"}
SKIP_FILES = {"config.cfg", "autoexec.cfg", "custom.hpk", "voice_ban.dt", "steam_autocloud.vdf"}
LARGEST = 256e9  # a bigger removable disk is more likely a backup disk than a card
SPARE = 32 * 2**20  # for saves, settings and crash dumps
CHUNK = 2**20
BATCH = 64 * 2**20  # copied and checked at a time; after an interruption only the last one is repeated


class Problem(Exception):
    """Something the user has to change; shown without a traceback."""


def mib(size):
    return f"{size / 2**20:.0f} MB"


# ---- the games ----

def steam_games():
    """The Half-Life folder of every Steam library. Counter-Strike 1.6 is installed into the same folder."""
    home, found = Path.home(), []
    for steam in (".steam/steam", ".local/share/Steam", ".var/app/com.valvesoftware.Steam/.local/share/Steam",
                  "snap/steam/common/.local/share/Steam"):
        listing = home / steam / "steamapps/libraryfolders.vdf"
        if not listing.is_file():
            continue
        for path in re.findall(r'"path"\s+"(.*)"', listing.read_text(errors="replace")):
            folder = (Path(path) / "steamapps/common/Half-Life").resolve()
            if folder.is_dir() and folder not in found:
                found.append(folder)
    return found


def missing_files(folder, game):
    names = {f.name.lower() for f in folder.iterdir()}
    if "pak0.pak" in names:  # an installation from the CD keeps most files in there
        return NEEDED[game] & {"liblist.gam"} - names
    for sub in folder.iterdir():
        if sub.name.lower() == "maps" and sub.is_dir():
            names |= {"maps/" + f.name.lower() for f in sub.iterdir()}
    return NEEDED[game] - names


def find_games(bases):
    """{game: folder} of the complete ones, and a line about each incomplete one."""
    games, notes = {}, []
    for base in bases:
        for folder in sorted(base.iterdir()):
            game = folder.name.lower()
            if game not in NEEDED or game in games or not folder.is_dir():
                continue
            missing = missing_files(folder, game)
            if missing:
                notes.append(f"{folder} is not a complete {TITLE[game]}: no {', '.join(sorted(missing))}")
            else:
                games[game] = folder
    return games, notes


def list_files(folder):
    """{path on the card: file} and the ones a FAT card cannot hold."""
    files, seen, refused = {}, set(), []
    for top, folders, names in os.walk(folder, followlinks=True):
        rel = Path(top).relative_to(folder)
        if rel == Path("."):
            folders[:] = [d for d in folders if d.lower() not in SKIP_FOLDERS]
            names = [n for n in names if n.lower() not in SKIP_FILES]
        folders.sort()
        for name in sorted(names):
            path = rel / name
            if path.suffix.lower() in SKIP_SUFFIXES or not (folder / path).is_file():
                continue
            key = path.as_posix().lower()
            # FAT ignores capitals, so of two names that differ only in them one has to stay behind.
            if key in seen or re.search(r'[<>:"\\|?*\x00-\x1f]|[. ](/|$)', path.as_posix()):
                refused.append(folder / path)
                continue
            seen.add(key)
            files[path.as_posix()] = folder / path
    return files, refused


def pack_extras(sources, out):
    """Menu and button pictures, fonts and touch menus. Not compressed: quicker on the board."""
    files = {}
    for source, wanted in sources:
        found = [f for f in sorted(source.rglob("*"))
                 if f.is_file() and f.suffix != ".svg" and f.relative_to(source).parts[0] != "scripts"
                 and (wanted is None or f.relative_to(source).parts[0] in wanted)
                 and not any(part.startswith(".") for part in f.relative_to(source).parts)]
        if not found:
            return False
        files.update((f.relative_to(source).as_posix(), f) for f in found)
    with zipfile.ZipFile(out, "w", zipfile.ZIP_STORED) as pack:
        for name in sorted(files):
            # A fixed date: the same contents give the same file, which is then not copied again.
            pack.writestr(zipfile.ZipInfo(name), files[name].read_bytes())
    os.utime(out, (1577836800, 1577836800))
    return True


# ---- the card ----

def find_cards(listing):
    """Removable disks from lsblk's list as (partition or None, description, what is wrong with it, size).

    Everything this tool writes goes to a disk from this list."""
    cards = []
    for disk in listing["blockdevices"]:
        if disk["type"] != "disk" or disk["hotplug"] not in (True, "1") or not int(disk["size"] or 0):
            continue
        parts = disk.get("children") or [disk]
        if any((p["mountpoint"] or "").startswith(("/boot", "/home", "/usr", "/var", "[")) or p["mountpoint"] == "/"
               for p in parts):
            continue
        text = f"{disk['path']}, {int(disk['size']) / 1e9:.0f} GB" + (f", {disk['model'].strip()}" if disk["model"] else "")
        # The board takes the first FAT partition too.
        fat = next((p for p in parts if p["fstype"] in ("vfat", "exfat")), None)
        wrong = None
        if disk["pttype"] == "gpt":
            wrong = "it has a GPT partition table and the board reads only MBR (also called MS-DOS) ones"
        elif not fat:
            wrong = "it has no FAT32 or exFAT partition"
        cards.append((fat, text, wrong, int(disk["size"])))
    return cards


def lsblk():
    # Without NAME, lsblk puts the partitions beside their disk and not below it.
    columns = "NAME,PATH,SIZE,TYPE,FSTYPE,PTTYPE,HOTPLUG,MOUNTPOINT,MODEL"
    return json.loads(subprocess.run(["lsblk", "-J", "-b", "-o", columns], check=True, capture_output=True, text=True).stdout)


def card_at(folder, cards):
    """The card that is mounted at this folder, for --card."""
    for fat, text, wrong, _ in cards:
        if fat and fat["mountpoint"] and Path(fat["mountpoint"]) == folder.resolve():
            if wrong:
                raise Problem(f"The board cannot read this card ({text}): {wrong}.")
            return fat, text
    raise Problem(f"{folder} is not the folder of a removable FAT32 or exFAT card. Nothing was written.")


def wait_for_card():
    told = False
    while True:
        cards = [card for card in find_cards(lsblk()) if card[3] <= LARGEST]
        if len(cards) > 1:
            raise Problem("More than one removable disk:\n  " + "\n  ".join(card[1] for card in cards)
                          + "\nTake the others out, or name the folder of the card with --card.")
        if cards:
            fat, text, wrong, _ = cards[0]
            if wrong:
                raise Problem(f"The board cannot read this card ({text}): {wrong}.\nFormat it with an MBR partition table "
                              "and one FAT32 or exFAT partition. That erases the card, so this tool does not do it.")
            return fat, text
        if not told:
            print("No card found. Put it in the reader of this PC; if it is in there, take it out and push it in again.\n"
                  "Waiting (Ctrl+C stops) ...", flush=True)
            told = True
        time.sleep(1)


def mount(part):
    if not part["mountpoint"]:
        done = subprocess.run(["udisksctl", "mount", "-b", part["path"]], capture_output=True, text=True)
        if done.returncode:
            raise Problem(f"{part['path']} cannot be mounted: {done.stderr.strip()}")
    done = subprocess.run(["findmnt", "-n", "-o", "TARGET", "-S", part["path"]], capture_output=True, text=True)
    if not done.stdout.strip():
        raise Problem(f"{part['path']} is not mounted")
    return Path(done.stdout.splitlines()[0])


# ---- copying ----

def is_current(src, out):
    """Same size and time. A file gets the time of the original only after it was read back correctly."""
    try:
        have = out.stat()
    except FileNotFoundError:
        return False
    want = src.stat()
    apart = abs(have.st_mtime - want.st_mtime)
    # FAT keeps even seconds of local time, so summer time can move it by an hour.
    return have.st_size == want.st_size and (apart <= 2 or abs(apart - 3600) <= 2)


class Progress:
    def __init__(self, total):
        self.total, self.done = total, 0
        self.start = self.shown = time.monotonic()

    def add(self, size):
        self.done += size
        if time.monotonic() - self.shown >= 2:
            self.shown = time.monotonic()
            speed = self.done / (self.shown - self.start)
            print(f"  {mib(self.done)} of {mib(self.total)}, {speed / 2**20:.1f} MB/s", flush=True)


def copy_file(src, out, progress):
    """Returns the checksum and the file, still open."""
    digest = hashlib.sha256()
    out.parent.mkdir(parents=True, exist_ok=True)
    writer = out.open("wb")
    try:
        with src.open("rb") as reader:
            while data := reader.read(CHUNK):
                digest.update(data)
                writer.write(data)
                progress.add(len(data))
    except BaseException:
        writer.close()
        raise
    return digest.digest(), writer


def write_files(todo, progress):
    """Desktops mount cards with "flush", where Linux waits 0.1 s whenever a written file is closed. So the files are
    written one after the other, which keeps each in one piece on the card, but closed in the background."""
    digests, closing = [], deque()
    with ThreadPoolExecutor(32) as pool:
        for src, out in todo:
            digest, writer = copy_file(src, out, progress)
            digests.append(digest)
            closing.append(pool.submit(writer.close))
            if len(closing) > 64:
                closing.popleft().result()
        for file in closing:
            file.result()
    return digests


def read_back(out):
    digest = hashlib.sha256()
    with out.open("rb") as reader:
        os.posix_fadvise(reader.fileno(), 0, 0, os.POSIX_FADV_DONTNEED)  # read the card, not the PC's memory
        while data := reader.read(CHUNK):
            digest.update(data)
    return digest.digest()


def batches(todo):
    batch, size = [], 0
    for item in todo:
        batch.append(item)
        size += item[0].stat().st_size
        if size >= BATCH:
            yield batch
            batch, size = [], 0
    if batch:
        yield batch


def copy_all(todo):
    progress, bad = Progress(sum(src.stat().st_size for src, _ in todo)), []
    for batch in batches(todo):
        digests = write_files(batch, progress)
        os.sync()
        for (src, out), digest in zip(batch, digests):
            if read_back(out) == digest:
                stat = src.stat()
                os.utime(out, (stat.st_mtime, stat.st_mtime))
            else:
                bad.append(out)
    os.sync()
    if bad:
        raise Problem(f"{len(bad)} files read back wrong, first {bad[0]}.\nStart this again; if it happens again, "
                      "the card or the reader is faulty.")


def games_folder(card):
    """The same choice as run_game() in host_lcd7b.c."""
    return card if (card / "valve").is_dir() and not (card / "games/valve").is_dir() else card / "games"


def install(games, card, extras=EXTRAS, confirm=lambda: True):
    """Copies the games to the mounted card. Returns the number of files copied, or None if not confirmed."""
    root = games_folder(card)
    if "valve" not in games and not (root / "valve").is_dir():
        raise Problem("Counter-Strike also needs the files of Half-Life.")
    with tempfile.TemporaryDirectory() as temporary:
        todo, space = [], os.statvfs(card)
        block, free = space.f_frsize, space.f_bavail * space.f_frsize
        for game, folder in games.items():
            files, refused = list_files(folder)
            pack = Path(temporary) / game / "extras.pk3"
            pack.parent.mkdir()
            if "extras.pk3" not in files:
                if pack_extras(extras[game], pack):
                    files["extras.pk3"] = pack
                else:
                    print(f"Without extras.pk3: half-life/setup.sh was not run. {MISSING[game]} will be missing.")
            changed = [(src, root / game / name) for name, src in files.items() if not is_current(src, root / game / name)]
            todo += changed
            print(f"{TITLE[game]}: {len(files)} files, {mib(sum(f.stat().st_size for f in files.values()))}; "
                  f"{len(files) - len(changed)} already on the card, {len(changed)} to copy")
            for path in refused:
                print(f"  left out, a FAT card cannot hold this name beside the others: {path}")
        need = SPARE
        for src, out in todo:
            need += -(-src.stat().st_size // block) * block
            need -= -(-out.stat().st_size // block) * block if out.exists() else 0
        if todo and free < need:
            raise Problem(f"Not enough space on the card: {mib(need)} needed, {mib(free)} free. Nothing was written.")
        if todo:
            if not confirm():
                return None
            copy_all(todo)
    return len(todo)


def main():
    cli = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    cli.add_argument("--from", dest="source", type=Path, metavar="DIR",
                     help='folder with "valve" and "cstrike" in it (default: the Half-Life folder in Steam)')
    cli.add_argument("--card", type=Path, metavar="DIR", help="folder where the card is mounted (default: find it)")
    cli.add_argument("--yes", action="store_true", help="copy without asking")
    args = cli.parse_args()

    if args.source and not args.source.is_dir():
        raise Problem(f"{args.source} is not a folder")
    games, notes = find_games([args.source] if args.source else steam_games())
    for note in notes:
        print(note)
    for game, folder in games.items():
        print(f"{TITLE[game]}: {folder}")
    for game in NEEDED:
        if game not in games and not args.source:
            print(f"{TITLE[game]} is not installed. In Steam: steam://install/{STEAM_ID[game]}")
    if not games:
        raise Problem("Nothing to copy.")

    part, text = card_at(args.card, find_cards(lsblk())) if args.card else wait_for_card()
    card = mount(part)
    print(f"Card: {text}, {card}")

    def confirm():
        return args.yes or input("Copy to this card? [y/N] ").strip().lower() in ("y", "yes")

    copied = install(games, card, confirm=confirm)
    if copied is None:
        print("Nothing copied.")
        return
    print(f"{copied} files copied and checked." if copied else "The card is up to date.")
    done = subprocess.run(["udisksctl", "unmount", "-b", part["path"]], capture_output=True, text=True)
    print("Take the card out and put it in the board." if done.returncode == 0
          else f"Eject the card before you take it out: {done.stderr.strip()}")


if __name__ == "__main__":
    try:
        main()
    except Problem as problem:
        sys.exit(str(problem))
    except OSError as error:
        sys.exit(f"{error}\nThe copy is not complete. Start this again to continue.")
    except KeyboardInterrupt:
        sys.exit("\nStopped. Start this again to continue.")
