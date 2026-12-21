# SPDX-License-Identifier: GPL-2.0-or-later
from pathlib import Path
import sys


if __name__ == "__main__":
    firmware, update = map(Path, sys.argv[1:])
    # The supported STM32 EdgeTX bootloaders skip this file prefix.
    update.write_bytes(bytes(0x8000) + firmware.read_bytes())
