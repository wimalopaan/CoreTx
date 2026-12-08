# SPDX-License-Identifier: GPL-2.0-or-later
from contextlib import redirect_stdout
from importlib.util import module_from_spec, spec_from_file_location
from io import StringIO
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch


SPEC = spec_from_file_location(
    "report_firmware", Path(__file__).resolve().parents[1] / "tools" / "report_firmware.py"
)
REPORT = module_from_spec(SPEC)
SPEC.loader.exec_module(REPORT)


class FirmwareReportTest(unittest.TestCase):
    def command(self, tool, *args):
        if tool == "size":
            return "text data bss dec hex filename\n1000 20 300 1320 528 firmware.elf\n"
        symbols = "__stack_size A 800\n__flash_size A 20000\n__ram_size A 4000\n"
        if "--extern-only" not in args:
            symbols += " N 47ce1\n"
        return symbols

    def report(self, root, lto=False):
        output = root / "report.txt"
        argv = [
            "report_firmware.py", "--elf", str(root / "firmware.elf"),
            "--size", "size", "--nm", "nm", "--stack-dir", str(root),
            "--output", str(output),
        ]
        if lto:
            argv.append("--lto")
        with patch.object(sys, "argv", argv), patch.object(REPORT, "command", self.command):
            with redirect_stdout(StringIO()):
                REPORT.main()
        return output.read_text()

    def test_normal_report_ignores_stale_lto_frames_and_nameless_debug_symbols(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "main.cpp.su").write_text("main.cpp:1:1:main\t48\tstatic\n")
            (root / "old.elf.ltrans0.ltrans.su").write_text("old:1:1:old\t999\tstatic\n")
            report = self.report(root)
            self.assertIn("Flash (.text + .data): 1020 / 131072 bytes", report)
            self.assertIn("Static RAM (.data + .bss): 320 / 16384 bytes", report)
            self.assertIn("48 bytes (static): main.cpp:1:1:main", report)
            self.assertNotIn("999 bytes", report)

    def test_lto_report_uses_link_time_frames_instead_of_compile_time_frames(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "main.cpp.su").write_text("main.cpp:1:1:main\t999\tstatic\n")
            (root / "firmware.elf.ltrans0.ltrans.su").write_text(
                "main.cpp:1:1:main.constprop\t72\tstatic\n"
            )
            report = self.report(root, lto=True)
            self.assertIn("72 bytes (static): main.cpp:1:1:main.constprop", report)
            self.assertNotIn("999 bytes", report)

    def test_lto_report_rejects_missing_link_time_frames(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "main.cpp.su").write_text("main.cpp:1:1:main\t48\tstatic\n")
            with self.assertRaisesRegex(ValueError, "No compiler stack-usage records"):
                self.report(root, lto=True)


if __name__ == "__main__":
    unittest.main()
