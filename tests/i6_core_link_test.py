# SPDX-License-Identifier: GPL-2.0-or-later
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest


COMPILER = sys.argv.pop(1)
DIRECT_BOOT = len(sys.argv) > 1 and sys.argv[1] == "flash"
if DIRECT_BOOT:
    sys.argv.pop(1)
LINKER = (Path(__file__).resolve().parents[1] / "platform" / "kl16" /
          ("flash.ld" if DIRECT_BOOT else "core_probe.ld"))


class I6CoreLinkTest(unittest.TestCase):
    def link(self, payload, flash_config=True):
        entry = "Reset_Handler" if DIRECT_BOOT else "coretx_i6_core_probe"
        source = f'extern "C" void {entry}() noexcept {{}}\n'
        if DIRECT_BOOT:
            source += 'const unsigned vectors[48] __attribute__((used,section(".isr_vector"))) = {};\n'
            if flash_config:
                source += (
                    'const unsigned config[4] __attribute__((used,section(".kl16_flash_config"))) = {};\n'
                )
        source += payload + "\n"
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            obj = root / "probe.o"
            compile_result = subprocess.run(
                [COMPILER, "-mcpu=cortex-m0plus", "-mthumb", "-ffreestanding",
                 "-fno-exceptions", "-fno-unwind-tables", "-fno-asynchronous-unwind-tables",
                 "-x", "c++", "-c", "-o", str(obj), "-"],
                input=source, text=True, capture_output=True,
            )
            self.assertEqual(compile_result.returncode, 0, compile_result.stderr)
            return subprocess.run(
                [COMPILER, "-mcpu=cortex-m0plus", "-mthumb", "-nostdlib",
                 f"-T{LINKER}", "-Wl,--gc-sections", "-Wl,--undefined=i6_extra",
                 str(obj), "-o", str(root / "probe.elf")],
                text=True, capture_output=True,
            )

    def test_small_probe_fits(self):
        result = self.link('extern "C" { unsigned char i6_extra[16]; }')
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_flash_respects_its_budget(self):
        if DIRECT_BOOT:
            result = self.link('extern "C" const unsigned char i6_extra[59393] = {};')
            self.assertEqual(result.returncode, 0, result.stderr)
        size = 65537 if DIRECT_BOOT else 59393
        result = self.link(f'extern "C" const unsigned char i6_extra[{size}] = {{}};')
        self.assertNotEqual(result.returncode, 0)
        self.assertRegex(result.stderr, r"will not fit in region `FLASH'|region `FLASH' overflowed")

    def test_static_ram_preserves_the_stack(self):
        result = self.link('extern "C" { unsigned char i6_extra[6145]; }')
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("static RAM overlaps", result.stderr)

    def test_vector_and_security_sections_are_rejected(self):
        for section in (".isr_vector", ".interrupts", ".FlashConfig", ".flash_config"):
            with self.subTest(section=section):
                result = self.link(
                    'extern "C" const unsigned char i6_extra[4] '
                    f'__attribute__((section("{section}"))) = {{}};'
                )
                self.assertNotEqual(result.returncode, 0)
                expected = ("48 reset vector entries"
                            if DIRECT_BOOT and section == ".isr_vector" else "must not contain")
                self.assertIn(expected, result.stderr)

    @unittest.skipUnless(DIRECT_BOOT, "only the direct-boot layout has a configuration field")
    def test_flash_configuration_is_required_and_cannot_overlap(self):
        result = self.link("", flash_config=False)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("requires one 16-byte flash configuration field", result.stderr)
        result = self.link(
            'extern "C" const unsigned char i6_extra[1024] __attribute__((section(".startup"))) = {};'
        )
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("startup overlaps the flash configuration", result.stderr)


if __name__ == "__main__":
    unittest.main()
