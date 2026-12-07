# SPDX-License-Identifier: GPL-2.0-or-later
"""Package only the FS-i6 application area for the original serial bootloader."""

import argparse
import binascii
from pathlib import Path
import struct
import sys


APPLICATION = 0x1800
SIGNATURE_OFFSET = 0x2780 - APPLICATION
PAYLOAD_SIZE = 0xFFFD - APPLICATION
IMAGE_SIZE = PAYLOAD_SIZE + 2
MAGIC = (0xC87251CC, 0x92017EA0)
STACK_TOP = 0x20001800


def validate_payload(payload):
    if not SIGNATURE_OFFSET + 16 <= len(payload) <= PAYLOAD_SIZE:
        raise ValueError("unexpected application size; never supply a full-flash/bootloader image")
    magic_a, magic_b, length, _version = struct.unpack_from("<4I", payload, SIGNATURE_OFFSET)
    if (magic_a, magic_b) != MAGIC or length != PAYLOAD_SIZE:
        raise ValueError("invalid FS-i6 boot metadata at application offset 0xF80")
    vectors = struct.unpack_from("<48I", payload)
    if vectors[0] != STACK_TOP:
        raise ValueError("invalid FS-i6 initial stack pointer")
    for index, vector in enumerate(vectors[1:], 1):
        if vector == 0 and index > 3:
            continue
        address = vector & ~1
        if not vector & 1 or not APPLICATION + 192 <= address < APPLICATION + len(payload):
            raise ValueError(f"invalid application vector {index}")
        if 0x2780 <= address < 0x2800:
            raise ValueError(f"application vector {index} points into metadata/padding")


def package(payload):
    validate_payload(payload)
    padded = payload + b"\xff" * (PAYLOAD_SIZE - len(payload))
    # CRC-16/CCITT-FALSE: polynomial 0x1021, initial value 0xFFFF, little-endian trailer.
    return padded + struct.pack("<H", binascii.crc_hqx(padded, 0xFFFF))


def check_image(image):
    if len(image) != IMAGE_SIZE:
        raise ValueError("expected the 59391-byte updater image, not ELF/HEX/full flash")
    payload = image[:-2]
    validate_payload(payload)
    expected = binascii.crc_hqx(payload, 0xFFFF)
    if struct.unpack_from("<H", image, PAYLOAD_SIZE)[0] != expected:
        raise ValueError("FS-i6 application CRC mismatch")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    pack = commands.add_parser("pack", help="pad and checksum an application-only objcopy binary")
    pack.add_argument("input", type=Path)
    pack.add_argument("output", type=Path)
    verify = commands.add_parser("check", help="verify an existing updater image without flashing")
    verify.add_argument("image", type=Path)
    args = parser.parse_args()
    try:
        if args.command == "pack":
            if args.input.resolve() == args.output.resolve():
                raise ValueError("input and output must be different files")
            image = package(args.input.read_bytes())
            check_image(image)
            args.output.write_bytes(image)
            print(f"{args.output}: {len(image)} bytes, application only, bootloader excluded")
        else:
            check_image(args.image.read_bytes())
            print(f"{args.image}: application vectors, metadata and CRC OK")
    except (OSError, ValueError, struct.error) as error:
        print(f"FS-i6 image error: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
