#!/usr/bin/env python3
"""
fw_patch.py — post-build step: write image_size and crc32 into the
FirmwareHeader of a linked application binary.

    python3 tools/fw_patch.py build/ota/dashboard.bin --copy-to build/ota

The linker cannot know the final size or CRC of the image it is producing,
so the header is linked with zeros and patched here. Layout must match
struct FirmwareHeader in lib/ota/ota_format.hpp:

    offset 0x200:  magic, header_version, fw_version, image_size, crc32  (5 x u32, little-endian)
                   build[16], reserved[3 x u32]

CRC: zlib.crc32 (IEEE 802.3) over the whole image with the crc32 field
set to zero — exactly what fw_image_crc() computes on the device.
"""
import argparse
import os
import shutil
import struct
import sys
import zlib

HEADER_OFFSET = 0x200
HEADER_FMT = "<5I16s3I"          # 48 bytes
FW_MAGIC = 0x5746504F             # "OPFW"
SLOT_A_SIZE = 192 * 1024
CRC_FIELD = HEADER_OFFSET + 16    # magic, header_version, fw_version, image_size → crc32


def image_crc(data: bytes) -> int:
    zeroed = data[:CRC_FIELD] + b"\0\0\0\0" + data[CRC_FIELD + 4:]
    return zlib.crc32(zeroed) & 0xFFFFFFFF


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("bin", help="raw binary from objcopy -O binary")
    ap.add_argument("--copy-to", help="also write openpane_v<version>.bin into this directory")
    args = ap.parse_args()

    data = bytearray(open(args.bin, "rb").read())
    if len(data) < HEADER_OFFSET + struct.calcsize(HEADER_FMT):
        sys.exit(f"{args.bin}: too small to contain a firmware header")

    magic, hver, version, _size, _crc, build, *_ = struct.unpack_from(HEADER_FMT, data, HEADER_OFFSET)
    if magic != FW_MAGIC:
        sys.exit(f"{args.bin}: no firmware header at 0x{HEADER_OFFSET:X} (magic 0x{magic:08X})")
    if len(data) > SLOT_A_SIZE:
        sys.exit(f"{args.bin}: {len(data)} bytes does not fit slot A ({SLOT_A_SIZE})")

    struct.pack_into("<I", data, HEADER_OFFSET + 12, len(data))   # image_size
    crc = image_crc(bytes(data))
    struct.pack_into("<I", data, CRC_FIELD, crc)                  # crc32
    open(args.bin, "wb").write(data)

    print(f"fw_patch: {os.path.basename(args.bin)}  v{version}  {len(data)} bytes  "
          f"crc 0x{crc:08X}  build {build.rstrip(b'\0').decode(errors='replace')}")
    if args.copy_to:
        out = os.path.join(args.copy_to, f"openpane_v{version}.bin")
        shutil.copyfile(args.bin, out)
        print(f"fw_patch: wrote {out}")


if __name__ == "__main__":
    main()
