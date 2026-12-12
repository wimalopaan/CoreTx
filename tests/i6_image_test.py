# SPDX-License-Identifier: GPL-2.0-or-later
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest


OBJCOPY, NM, ELF, HEX, BIN, CRSF = sys.argv[1:7]
del sys.argv[1:7]


class I6ImageTest(unittest.TestCase):
    def test_swd_image_matches_elf_and_can_boot_from_reset(self):
        flash_size = 0x10000
        with tempfile.TemporaryDirectory() as directory:
            binary = Path(directory) / "flash.bin"
            subprocess.run([OBJCOPY, "-I", "ihex", "-O", "binary", "--gap-fill=0xff",
                            "--pad-to=0x10000", HEX, binary], check=True)
            image = binary.read_bytes()
            subprocess.run([OBJCOPY, "-O", "binary", "--gap-fill=0xff", ELF, binary], check=True)
            firmware = binary.read_bytes()

        self.assertEqual(len(image), flash_size)
        self.assertLessEqual(len(firmware), flash_size)
        self.assertEqual(Path(BIN).read_bytes(), firmware, "BIN and ELF differ")
        self.assertTrue(image == firmware.ljust(flash_size, b"\xff"), "HEX and ELF differ")
        self.assertEqual(image[0x400:0x410], b"\xff" * 12 + b"\xfe\xfb\xff\xff")

        symbols = {}
        for line in subprocess.check_output([NM, "--defined-only", ELF], text=True).splitlines():
            fields = line.split()
            if len(fields) == 3:
                address, _, name = fields
                symbols[name] = int(address, 16)

        vectors = struct.unpack_from("<48I", image)
        self.assertIn("main", symbols, "Ozone requires a main symbol for its default startup point")
        self.assertEqual(vectors[0], 0x20001800)
        self.assertEqual(vectors[1], symbols["Reset_Handler"] | 1)
        dma_handlers = {18: "DMA2_IRQHandler"}
        if CRSF == "1":
            dma_handlers[16] = "DMA0_IRQHandler"
        for slot, vector in enumerate(vectors[2:], start=2):
            name = dma_handlers.get(slot, "Default_Handler")
            self.assertIn(name, symbols)
            self.assertEqual(vector, symbols[name] | 1)
        for vector in vectors[1:]:
            address = vector & ~1
            self.assertTrue(0xc0 <= address < 0x400 or 0x410 <= address < len(firmware),
                            f"vector targets invalid flash address {address:#x}")


if __name__ == "__main__":
    unittest.main()
