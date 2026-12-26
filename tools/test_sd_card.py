"""Run with python3 tools/test_sd_card.py [folder of a mounted FAT test image]. Touches no disk without the argument."""
from contextlib import redirect_stdout
import io
import os
from pathlib import Path
import sys
import tempfile
import unittest
import zipfile

import sd_card
from sd_card import Problem

IMAGE = Path(sys.argv.pop(1)) if len(sys.argv) > 1 and os.path.ismount(sys.argv[1]) else None


def write(file, data):
    file.parent.mkdir(parents=True, exist_ok=True)
    file.write_bytes(data)
    os.utime(file, (1234567891.7, 1234567891.7))  # odd, with a fraction: FAT cannot keep it exactly


def disk(path, size=2e9, hotplug=True, pttype="dos", children=(), **more):
    return {"path": path, "size": int(size), "type": "disk", "fstype": None, "pttype": pttype, "hotplug": hotplug,
            "mountpoint": None, "model": None, "children": list(children)} | more


def part(path, fstype="vfat", mountpoint=None):
    return {"path": path, "size": 1, "type": "part", "fstype": fstype, "mountpoint": mountpoint}


class Copy(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory(dir=IMAGE)
        self.addCleanup(tmp.cleanup)
        source = tempfile.TemporaryDirectory()
        self.addCleanup(source.cleanup)
        self.card, self.src = Path(tmp.name), Path(source.name) / "Half-Life"
        for game, names in sd_card.NEEDED.items():
            for name in names | {"config.cfg", "SAVE/a.sav", "dlls/hl.so", "media/logo.avi", "sound/Vox/_Comma.wav"}:
                write(self.src / game / name, f"{game} {name}".encode() * 50000)
        engine, client, own = (Path(source.name) / name for name in ("engine", "client", "own"))
        for name in ("gfx/a.png", "a.svg", "scripts/b.py", ".git"):
            write(engine / name, b"x")
        for name in ("touch/a.png", "touch/b.cfg", "sound/c.wav"):
            write(client / name, b"x")
        write(own / "touch/b.cfg", b"own")
        self.extras = {"valve": [(engine, None)], "cstrike": [(client, {"touch"}), (own, None)]}

    def install(self, games=None, **more):
        with redirect_stdout(io.StringIO()):
            return sd_card.install(games or sd_card.find_games([self.src])[0], self.card, extras=self.extras, **more)

    def test_copy_and_repeat(self):
        write(self.card / "photo.jpg", b"mine")
        write(self.card / "games/valve/maps/my_own.bsp", b"mine")
        count = len(sd_card.NEEDED["valve"] | sd_card.NEEDED["cstrike"]) + 1 + 2 + 2  # liblist.gam twice, sounds, extras
        self.assertEqual(self.install(), count)
        self.assertEqual(self.install(), 0)
        valve = self.card / "games/valve"
        self.assertEqual((valve / "maps/c0a0.bsp").read_bytes(), (self.src / "valve/maps/c0a0.bsp").read_bytes())
        for name in ("config.cfg", "SAVE", "dlls", "media"):
            self.assertFalse((valve / name).exists(), name)
        self.assertEqual(zipfile.ZipFile(valve / "extras.pk3").namelist(), ["gfx/a.png"])
        touch = zipfile.ZipFile(self.card / "games/cstrike/extras.pk3")
        self.assertEqual(touch.namelist(), ["touch/a.png", "touch/b.cfg"])
        self.assertEqual(touch.read("touch/b.cfg"), b"own")
        self.assertEqual((self.card / "photo.jpg").read_bytes(), b"mine")
        self.assertEqual((valve / "maps/my_own.bsp").read_bytes(), b"mine")

    def test_interrupted(self):
        real, calls = sd_card.copy_file, []

        def stop(src, out, progress):
            calls.append(out)
            if len(calls) == 4:
                out.parent.mkdir(parents=True, exist_ok=True)
                out.write_bytes(src.read_bytes()[:100])
                raise OSError("card removed")
            return real(src, out, progress)

        sd_card.copy_file = stop
        try:
            self.assertRaises(OSError, self.install)
        finally:
            sd_card.copy_file = real
        # None of them was checked, so all are copied again.
        self.assertEqual(self.install(), 11)
        self.assertEqual(self.install(), 0)

    def test_continues(self):
        real, size = sd_card.write_files, sd_card.BATCH
        self.addCleanup(setattr, sd_card, "write_files", real)
        self.addCleanup(setattr, sd_card, "BATCH", size)
        done = []

        def stop(batch, progress):
            if len(done) == 3:
                raise KeyboardInterrupt
            done.append(batch)
            return real(batch, progress)

        sd_card.write_files, sd_card.BATCH = stop, 1
        self.assertRaises(KeyboardInterrupt, self.install)
        sd_card.write_files = real
        self.assertEqual(self.install(), 8)

    def test_bad_card(self):
        real = sd_card.read_back
        sd_card.read_back = lambda out: b"" if out.name == "gfx.wad" else real(out)
        try:
            self.assertRaisesRegex(Problem, "gfx.wad", self.install)
        finally:
            sd_card.read_back = real
        self.assertEqual(self.install(), 1)

    def test_not_confirmed_or_full(self):
        self.assertIsNone(self.install(confirm=lambda: False))
        spare, sd_card.SPARE = sd_card.SPARE, 2**60
        try:
            self.assertRaisesRegex(Problem, "Not enough space", self.install)
        finally:
            sd_card.SPARE = spare
        self.assertEqual(list(self.card.iterdir()), [])

    def test_games(self):
        cs = {"cstrike": self.src / "cstrike"}
        self.assertRaisesRegex(Problem, "Half-Life", self.install, cs)
        (self.card / "valve").mkdir()  # the other place the firmware looks in
        self.assertEqual(self.install(cs), 5)
        self.assertTrue((self.card / "cstrike/cstrike.wad").is_file())
        (self.src / "valve/halflife.wad").unlink()
        games, notes = sd_card.find_games([self.src])
        self.assertEqual(list(games), ["cstrike"])
        self.assertIn("halflife.wad", notes[0])

    def test_names(self):
        for name in ("maps/C0A0.bsp", "sound/what?.wav", "sound/end./a.wav"):
            write(self.src / "valve" / name, b"x")
        files, refused = sd_card.list_files(self.src / "valve")
        self.assertEqual(len(refused), 3)
        self.assertEqual(len([name for name in files if name.lower() == "maps/c0a0.bsp"]), 1)


class Cards(unittest.TestCase):
    def find(self, *disks):
        return sd_card.find_cards({"blockdevices": list(disks)})

    def test_only_removable(self):
        inside = disk("/dev/nvme0n1", hotplug=False, children=[part("/dev/nvme0n1p1", mountpoint="/boot/efi")])
        system = disk("/dev/sda", children=[part("/dev/sda1"), part("/dev/sda2", "ext4", "/")])
        empty = disk("/dev/mmcblk1", size=0)
        loop = disk("/dev/loop0", type="loop")
        card = disk("/dev/mmcblk0", children=[part("/dev/mmcblk0p1", "ext4"), part("/dev/mmcblk0p2", mountpoint="/mnt/c")])
        found = self.find(inside, system, empty, loop, card)
        self.assertEqual([fat["path"] for fat, *_ in found], ["/dev/mmcblk0p2"])
        self.assertIsNone(found[0][2])
        self.assertEqual(sd_card.card_at(Path("/mnt/c"), found)[0]["path"], "/dev/mmcblk0p2")
        for folder in ("/", "/boot/efi", "/mnt", "/tmp"):
            self.assertRaises(Problem, sd_card.card_at, Path(folder), found)

    def test_real_list(self):
        top = sd_card.lsblk()["blockdevices"]
        self.assertTrue(top)
        self.assertNotIn("part", {entry["type"] for entry in top})
        for fat, *_ in sd_card.find_cards({"blockdevices": top}):
            self.assertNotIn(fat and fat["mountpoint"], ("/", "/boot", "/boot/efi"))

    def test_unreadable(self):
        self.assertIn("GPT", self.find(disk("/dev/sdb", pttype="gpt", children=[part("/dev/sdb1")]))[0][2])
        self.assertIn("no FAT32", self.find(disk("/dev/sdb", children=[part("/dev/sdb1", "ntfs")]))[0][2])
        plain = self.find(disk("/dev/sdb", pttype=None, fstype="exfat", children=[]))[0]
        self.assertEqual((plain[0]["path"], plain[2]), ("/dev/sdb", None))

    def test_choice(self):
        card, big = disk("/dev/sdb", children=[part("/dev/sdb1")]), disk("/dev/sdc", 2e12, children=[part("/dev/sdc1")])
        real = sd_card.lsblk
        self.addCleanup(setattr, sd_card, "lsblk", real)
        sd_card.lsblk = lambda: {"blockdevices": [big, card]}
        self.assertEqual(sd_card.wait_for_card()[0]["path"], "/dev/sdb1")
        sd_card.lsblk = lambda: {"blockdevices": [card, disk("/dev/sdd", children=[part("/dev/sdd1")])]}
        self.assertRaisesRegex(Problem, "More than one", sd_card.wait_for_card)


if __name__ == "__main__":
    unittest.main()
