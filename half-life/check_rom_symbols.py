"""check_rom_symbols.py <nm> <library> <ROM linker script>...: fails if the library defines a function that the chip's ROM has too.

The linker scripts of ESP-IDF assign the addresses of the ROM's functions, and an assignment wins over a definition
without a word. The engine then calls the ROM's version: its unpacker has a larger state than the engine's and wrote past it.
"""
import re
import subprocess
import sys

nm, library, *scripts = sys.argv[1:]
rom = set()
for script in scripts:
    with open(script, encoding="utf-8") as text:
        rom.update(re.findall(r"^\s*([A-Za-z_]\w*)\s*=\s*0x", text.read(), re.M))
output = subprocess.check_output([nm, "-g", "--defined-only", "--format=posix", library], text=True, stderr=subprocess.DEVNULL)
own = {fields[0] for line in output.splitlines() if len(fields := line.split()) >= 2 and len(fields[1]) == 1}
both = sorted(own & rom)
if both:
    sys.exit("In the ROM too, give them another name (rom_names in main/CMakeLists.txt): " + " ".join(both))
