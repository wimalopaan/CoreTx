# SPDX-License-Identifier: GPL-2.0-or-later
import binascii
import importlib.util
from pathlib import Path
import struct
import unittest


SPEC = importlib.util.spec_from_file_location(
    "i6_image", Path(__file__).resolve().parents[1] / "tools" / "i6_image.py"
)
i6_image = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(i6_image)


def application():
    payload = bytearray(b"\xff" * 0x1100)
    struct.pack_into("<48I", payload, 0, i6_image.STACK_TOP, *([0x2801] * 47))
    struct.pack_into("<4I", payload, 0xF80, *i6_image.MAGIC, 0xE7FD, 14)
    return payload


class I6ImageTest(unittest.TestCase):
    def test_application_only_image_matches_original_bootloader_contract(self):
        payload = application()
        image = i6_image.package(payload)
        self.assertEqual(len(image), 59391)
        self.assertEqual(image[:len(payload)], payload)
        self.assertEqual(image[len(payload):-2], b"\xff" * (0xE7FD - len(payload)))
        self.assertEqual(struct.unpack_from("<H", image, len(image) - 2)[0],
                         binascii.crc_hqx(image[:-2], 0xFFFF))
        i6_image.check_image(image)

    def test_corruption_and_truncation_are_rejected(self):
        image = bytearray(i6_image.package(application()))
        image[0x1080] ^= 1
        with self.assertRaisesRegex(ValueError, "CRC"):
            i6_image.check_image(image)
        with self.assertRaisesRegex(ValueError, "59391-byte"):
            i6_image.check_image(image[:-1])

    def test_full_flash_and_oversized_input_are_rejected(self):
        for payload in (b"\xff" * 65536, application() + b"\xff" * 59391):
            with self.subTest(length=len(payload)):
                with self.assertRaisesRegex(ValueError, "size"):
                    i6_image.package(payload)

    def test_metadata_magic_and_length_are_required(self):
        for offset in (0xF80, 0xF84, 0xF88):
            with self.subTest(offset=offset):
                payload = application()
                payload[offset] ^= 1
                with self.assertRaisesRegex(ValueError, "metadata"):
                    i6_image.package(payload)

    def test_vectors_cannot_target_bootloader_ram_metadata_or_absent_code(self):
        for vector in (0x101, 0x20000001, 0x2781, 0x27FF, 0xFFFF, 0x2800, 0):
            with self.subTest(vector=hex(vector)):
                payload = application()
                struct.pack_into("<I", payload, 4, vector)
                with self.assertRaisesRegex(ValueError, "vector"):
                    i6_image.package(payload)
        payload = application()
        struct.pack_into("<I", payload, 0, 0x20000000)
        with self.assertRaisesRegex(ValueError, "stack"):
            i6_image.package(payload)


if __name__ == "__main__":
    unittest.main()
