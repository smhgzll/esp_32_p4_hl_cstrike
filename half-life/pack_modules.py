"""Pack the game modules into the image of the "modules" flash partition (modules_esp32.c reads it)."""

from argparse import ArgumentParser
from pathlib import Path
import struct
import zlib

MAGIC = b"LSHLMOD1"
ENTRY = struct.Struct("<24sIII")
ALIGN = 16


def pack(modules, build_id):
    offset = len(MAGIC) + 8 + ENTRY.size * len(modules)
    table, data = [], b""
    for name, content in modules:
        encoded = name.encode("ascii")
        if len(encoded) >= 24:
            raise ValueError(f"Module name too long: {name}")
        padding = -(offset + len(data)) % ALIGN
        data += b"\0" * padding
        table.append(ENTRY.pack(encoded, offset + len(data), len(content), zlib.crc32(content)))
        data += content
    return MAGIC + struct.pack("<II", len(modules), build_id) + b"".join(table) + data


def main():
    cli = ArgumentParser(description=__doc__)
    cli.add_argument("output", type=Path)
    cli.add_argument("--id", type=lambda text: int(text, 16), required=True,
                     help="hexadecimal build ID, compiled into the firmware as well")
    cli.add_argument("--limit", type=lambda text: int(text, 0), default=6 << 20)
    cli.add_argument("modules", nargs="+", help="name=file")
    args = cli.parse_args()
    modules = [(name, Path(file).read_bytes()) for name, file in (item.split("=", 1) for item in args.modules)]
    image = pack(modules, args.id)
    if len(image) > args.limit:
        raise SystemExit(f"Modules need {len(image)} bytes, the partition has {args.limit}")
    args.output.write_bytes(image)
    print(f"{args.output}: {len(image)} bytes, {len(modules)} modules")


if __name__ == "__main__":
    main()
