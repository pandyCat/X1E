"""Make ROM-free 2D boot disks that display JIS level 1 and level 2 glyphs."""

import argparse
from pathlib import Path
from struct import pack_into


# JIS code and corresponding turbo glyph number (試験に出るX1, fig. 3-2).
GLYPHS = ((0x467C, 0xEDC), (0x4B5C, 0xD7C), (0x3441, 0x681),
          (0x3B7A, 0x97A), (0x2422, 0x082))
# Include the first glyph, both sides of the Shift-JIS range break, and the
# three column blocks of JIS rows 70h–74h where the turbo address order changes.
LEVEL2_GLYPHS = ((0x5021, 0x1001), (0x5422, 0x1082), (0x555C, 0x12BC),
                 (0x5E7E, 0x15DE), (0x5F21, 0x11E1), (0x7021, 0x1C01),
                 (0x7041, 0x1E01), (0x7061, 0x1D01), (0x7426, 0x1C86))


def boot_program(turbo, glyphs):
    program = bytearray.fromhex("F3")  # DI

    def port(address):
        program.extend((0x01, address & 0xFF, address >> 8))  # LD BC,address

    def load(value):
        program.extend((0x3E, value))  # LD A,value

    def output(address, value=None):
        port(address)
        if value is not None:
            load(value)
        program.extend((0xED, 0x79))  # OUT (C),A

    def read(address):
        port(address)
        program.extend((0xED, 0x78))  # IN A,(C)

    output(0x1A02, 0x20)
    for index, value in {0: 113, 1: 80, 4: 15 if turbo else 31, 6: 12 if turbo else 25,
                         7: 14 if turbo else 28, 9: 15 if turbo else 7, 12: 0, 13: 0}.items():
        output(0x1800, index)
        output(0x1801, value)
    # Clear the IPL's text attributes and set graphics palette index 1 to white.
    port(0x27FF)
    program.extend(bytes.fromhex("AF ED79 0B CB68 20F9"))  # XOR A; OUT (C),A; DEC BC; BIT 5,B; JR NZ,OUT
    output(0x1000, 0xAA)
    output(0x1100, 0xCE)
    output(0x1200, 0xF2)
    if turbo:
        output(0x1FD0, 0x64)  # 16 rasters per cell and fast 16-raster CG access

    for index, (jis, glyph) in enumerate(glyphs):
        column = 40 - 2 * len(glyphs) + 4 * index
        if turbo:
            for half in range(2):
                cell = 5 * 80 + column + half
                attribute = 0x80 | (half << 6) | (glyph >> 8)
                output(0x2000 + cell, 7)
                output(0x3000 + cell, glyph & 0xFF)
                output(0x3800 + cell, attribute)
                # Also draw the same half via a read from the fast CG port.
                output(0x37FF, glyph & 0xFF)
                output(0x3FFF, attribute)
                for row in range(16):
                    read(0x1400 + row)
                    output(0x4000 + row * 0x400 + 7 * 80 + column + half)
        else:
            output(0x0E80, jis >> 8)
            output(0x0E81, 0)
            output(0x0E82, 1)
            read(0x0E80)  # Get the JIS row's base address high byte.
            offset = ((jis & 0xFF) - 0x20) * 16
            program.extend((0xC6, offset >> 8))  # ADD A,immediate
            output(0x0E81)
            output(0x0E82, 0)
            output(0x0E80, offset & 0xFF)
            for row in range(16):
                address = 0x4000 + (row % 8) * 0x800 + (10 + row // 8) * 80 + column
                output(0x0E82, 1)
                read(0x0E80)
                output(address)
                read(0x0E81)
                output(address + 1)
                output(0x0E82, 0)
    program.append(0x76)  # HALT
    return program


def make_disk(turbo, glyphs=GLYPHS):
    program = boot_program(turbo, glyphs)
    first_sector = 32
    disk = bytearray(40 * 2 * 16 * 256)
    name = b"KANJI TURBO" if turbo else b"KANJI X1CK"
    disk[:18] = bytes((1,)) + name.ljust(13) + b"Sys "
    pack_into("<HHH", disk, 0x12, len(program), 0, 0)  # Length, load, entry.
    disk[0x1E] = first_sector
    disk[first_sector * 256:first_sector * 256 + len(program)] = program
    return disk


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    for model in ("x1ck", "turbo30"):
        (args.output / f"kanji-test-{model}.2d").write_bytes(make_disk(model == "turbo30"))
    (args.output / "kanji-test-turbo30-level2.2d").write_bytes(make_disk(True, GLYPHS + LEVEL2_GLYPHS))
