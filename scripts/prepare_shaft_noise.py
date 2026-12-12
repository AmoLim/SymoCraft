"""Build the periodic sampling tile used by the daylight shaft pass."""
import argparse
import hashlib
import random
import struct
import zipfile
import zlib
from pathlib import Path


def reference_tile(pack):
    if hashlib.sha256(pack.read_bytes()).hexdigest() != "4a61c33c87a7febe7ce898c51ca233683cd1d9854dd8fb7b0d039c88dec2fca2":
        raise ValueError("Expected the unmodified Complementary Reimagined r5.10 archive")
    with zipfile.ZipFile(pack) as archive:
        png = archive.read("shaders/lib/textures/noise.png")
    if png[16:29] != struct.pack(">IIBBBBB", 128, 128, 8, 2, 0, 0, 0):
        raise ValueError("Unsupported reference noise format")
    position = 8
    compressed = bytearray()
    while position < len(png):
        length, tag = struct.unpack_from(">I4s", png, position)
        if tag == b"IDAT":
            compressed.extend(png[position + 8:position + 8 + length])
        position += 12 + length
    data = zlib.decompress(compressed)
    tile = bytearray()
    previous = bytes(384)
    for start in range(0, len(data), 385):
        method = data[start]
        row = bytearray(data[start + 1:start + 385])
        for i in range(len(row)):
            left = row[i - 3] if i >= 3 else 0
            above = previous[i]
            corner = previous[i - 3] if i >= 3 else 0
            estimate = left + above - corner
            closest = min((left, above, corner), key=lambda value: abs(value - estimate))
            predictor = (0, left, above, (left + above) // 2, closest)[method]
            row[i] = (row[i] + predictor) & 255
        tile.extend(row[2::3])
        previous = row
    return tile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--pack", type=Path)
    args = parser.parse_args()
    # The stand-alone package has its own spatial noise input. Reference builds
    # explicitly use the locally supplied original texture at the same texels.
    tile = reference_tile(args.pack) if args.pack else random.Random(0).randbytes(128 * 128)
    words = [f"0x{word:08x}u" for word, in struct.iter_unpack("<I", tile)]
    lines = [", ".join(words[i:i + 8]) for i in range(0, len(words), 8)]
    args.output.write_text("static const uint shaft_tile[4096] = {\n" + ",\n".join(lines) + "\n};\n", encoding="ascii")


if __name__ == "__main__":
    main()
