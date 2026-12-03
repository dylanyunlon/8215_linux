import os
import struct
import sys
import zlib

out = sys.argv[1]
W, H = 96, 64


def pixel(x, y):
    return ((x * 255) // (W - 1), (y * 255) // (H - 1), ((x + y) * 255) // (W + H - 2))


def png(path, color_type, bit_depth, row_bytes_fn, palette=None):
    raw = b""
    for y in range(H):
        raw += b"\x00" + row_bytes_fn(y)

    def chunk(tag, data):
        c = struct.pack(">I", len(data)) + tag + data
        return c + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

    blob = b"\x89PNG\r\n\x1a\n"
    blob += chunk(b"IHDR", struct.pack(">IIBBBBB", W, H, bit_depth, color_type, 0, 0, 0))
    if palette:
        blob += chunk(b"PLTE", palette)
    blob += chunk(b"IDAT", zlib.compress(raw))
    blob += chunk(b"IEND", b"")
    open(os.path.join(out, path), "wb").write(blob)


png("rgb.png", 2, 8, lambda y: b"".join(bytes(pixel(x, y)) for x in range(W)))
png("rgba.png", 6, 8, lambda y: b"".join(bytes(pixel(x, y)) + bytes([(x * 255) // (W - 1)]) for x in range(W)))
png("gray.png", 0, 8, lambda y: bytes((x * 255) // (W - 1) for x in range(W)))
pal = b"".join(bytes([i * 16 % 256, i * 40 % 256, i * 90 % 256]) for i in range(16))
png("pal.png", 3, 4, lambda y: bytes(((x + y) % 16) << 4 | ((x + y + 1) % 16) for x in range(0, W, 2)), pal)

try:
    from PIL import Image
except ImportError:
    sys.stderr.write("gen_image_samples: Pillow not installed, JPEG samples are not generated\n")
    sys.exit(0)

img = Image.new("RGB", (W, H))
img.putdata([pixel(x, y) for y in range(H) for x in range(W)])
big = img.resize((640, 480))
big.save(os.path.join(out, "a.jpg"), quality=88)
big.save(os.path.join(out, "prog.jpg"), quality=80, progressive=True)
big.convert("L").save(os.path.join(out, "gray.jpg"), quality=85)
big.convert("CMYK").save(os.path.join(out, "cmyk.jpg"), quality=85)

open(os.path.join(out, "valid.gif"), "wb").write(bytes.fromhex(
    "47494638396101000100800000ff0000ffffff21f90401000000002c00000000010001000002024401003b"))
open(os.path.join(out, "valid.bmp"), "wb").write(
    b"BM" + struct.pack("<IHHI", 58, 0, 0, 54) + struct.pack("<IiiHHIIiiII", 40, 1, 1, 1, 24, 0, 4, 2835, 2835, 0, 0) + b"\x00\x00\xff\x00")
