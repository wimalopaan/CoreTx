# SPDX-License-Identifier: GPL-2.0-or-later
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest


COMPILER = sys.argv.pop(1)
IMAGE = Path(sys.argv.pop(1))
EXPECT_CRSF = sys.argv.pop(1) == "1"
EXPECT_USB = sys.argv.pop(1) == "1"
EXPECT_BUZZER = sys.argv.pop(1) == "1"
SD_IMAGE = sys.argv.pop(1)
LINKER = Path(__file__).resolve().parents[1] / "platform/stm32f2/flash.ld"


class T12ImageTest(unittest.TestCase):
    def link(self, payload):
        source = (
            'extern "C" void Reset_Handler() noexcept {}\n'
            'const unsigned vectors[97] __attribute__((used,section(".isr_vector"))) = {};\n'
            + payload + "\n"
        )
        with tempfile.TemporaryDirectory() as directory:
            result = subprocess.run(
                [COMPILER, "-mcpu=cortex-m3", "-mthumb", "-ffreestanding",
                 "-fno-exceptions", "-fno-unwind-tables", "-fno-asynchronous-unwind-tables",
                 "-nostdlib", f"-T{LINKER}", "-Wl,--gc-sections",
                 "-Wl,--undefined=t12_extra", "-x", "c++", "-", "-o",
                 str(Path(directory) / "probe.elf")],
                input=source, text=True, capture_output=True,
            )
        return result

    def test_application_vector_and_reset_address(self):
        image = IMAGE.read_bytes()
        stack, reset = struct.unpack_from("<II", image)
        self.assertEqual(stack, 0x20020000)
        self.assertEqual(reset & 1, 1)
        self.assertGreaterEqual(reset & ~1, 0x08008000 + 97 * 4)
        self.assertLess(reset & ~1, 0x08008000 + len(image))
        self.assertLessEqual(len(image), 480 * 1024)
        for offset in range(8, 97 * 4, 4):
            handler, = struct.unpack_from("<I", image, offset)
            self.assertEqual(handler & 1, 1)
            self.assertGreaterEqual(handler & ~1, 0x08008000 + 97 * 4)
            self.assertLess(handler & ~1, 0x08008000 + len(image))

    def test_small_application_fits(self):
        result = self.link('extern "C" { unsigned char t12_extra[16]; }')
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_edgetx_sd_image(self):
        image = IMAGE.read_bytes()
        tag = b"edgetx-t12-CoreTX\0"
        if not SD_IMAGE:
            self.assertNotIn(tag, image[:1024])
        else:
            self.assertEqual(Path(SD_IMAGE).read_bytes(), bytes(0x8000) + image)
            self.assertGreaterEqual(image[:1024].find(tag), 388)

    def test_usart2_and_dma_irqs_only_enabled_for_crsf(self):
        image = IMAGE.read_bytes()
        default_handler, = struct.unpack_from("<I", image, 2 * 4)
        for irq in (16, 17, 38):
            with self.subTest(irq=irq):
                handler, = struct.unpack_from("<I", image, (16 + irq) * 4)
                self.assertEqual(handler != default_handler, EXPECT_CRSF)

    def test_tim6_irq_only_enabled_for_sender(self):
        image = IMAGE.read_bytes()
        default_handler, = struct.unpack_from("<I", image, 2 * 4)
        handler, = struct.unpack_from("<I", image, (16 + 54) * 4)
        self.assertEqual(handler != default_handler, EXPECT_BUZZER)

    def test_otg_fs_irq_only_enabled_for_usb(self):
        image = IMAGE.read_bytes()
        default_handler, = struct.unpack_from("<I", image, 2 * 4)
        otg_fs_handler, = struct.unpack_from("<I", image, (16 + 67) * 4)
        self.assertEqual(otg_fs_handler != default_handler, EXPECT_USB)

    def test_flash_reserves_bootloader_sectors(self):
        result = self.link('extern "C" const unsigned char t12_extra[480 * 1024] = {};')
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("FLASH", result.stderr)

    def test_ram_reserves_stack(self):
        result = self.link('extern "C" { unsigned char t12_extra[120 * 1024 + 1]; }')
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("T12 static RAM overlaps", result.stderr)


if __name__ == "__main__":
    unittest.main()
