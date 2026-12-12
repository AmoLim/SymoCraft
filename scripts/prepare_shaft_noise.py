"""Build the periodic sampling tile used by the daylight shaft pass."""
import argparse
import hashlib
import random
import struct
import zipfile
import zlib
from pathlib import Path


def reference_tile(pack, expected_sha256):
    if hashlib.sha256(pack.read_bytes()).hexdigest() != expected_sha256.lower():
        raise ValueError("Noise archive SHA-256 mismatch. Check the file selected by SYMOCRAFT_REFERENCE_NOISE_PACK.")
    with zipfile.ZipFile(pack) as archive:
        candidates = [entry for entry in archive.infolist() if entry.filename.split("/")[-1] == "noise.png"]
        if len(candidates) != 1 or candidates[0].file_size > 1024 * 1024:
            raise ValueError("Expected one noise.png of at most 1 MiB")
        png = archive.read(candidates[0])
    if not png.startswith(b"\x89PNG\r\n\x1a\n") or png[16:29] != struct.pack(">IIBBBBB", 128, 128, 8, 2, 0, 0, 0):
        raise ValueError("Unsupported reference noise format")
    position = 8
    compressed = bytearray()
    while position < len(png):
        length, tag = struct.unpack_from(">I4s", png, position)
        if tag == b"IDAT":
            compressed.extend(png[position + 8:position + 8 + length])
        position += 12 + length
    decoder = zlib.decompressobj()
    data = decoder.decompress(compressed, 128 * 385 + 1)
    if len(data) != 128 * 385 or not decoder.eof:
        raise ValueError("Invalid noise scanlines")
    tile = bytearray()
    previous = bytes(384)
    for start in range(0, len(data), 385):
        method = data[start]
        if method > 4:
            raise ValueError("Unknown PNG filter")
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
    parser.add_argument("--sha256")
    args = parser.parse_args()
    if (args.pack is None) != (args.sha256 is None):
        parser.error("--pack and --sha256 must be specified together")
    tile = reference_tile(args.pack, args.sha256) if args.pack else random.Random(0).randbytes(128 * 128)
    words = [f"0x{word:08x}u" for word, in struct.iter_unpack("<I", tile)]
    lines = [", ".join(words[i:i + 8]) for i in range(0, len(words), 8)]
    args.output.write_text("static const uint shaft_tile[4096] = {\n" + ",\n".join(lines) + "\n};\n", encoding="ascii")


if __name__ == "__main__":
    main()
