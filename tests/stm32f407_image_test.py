# SPDX-License-Identifier: GPL-2.0-or-later
import pathlib
import struct
import subprocess
import sys


def main():
    nm, elf, firmware, crsf, internal_crsf, cache_bytes, discovery_count, usb, *sd_image = sys.argv[1:]
    entries = {
        fields[2]: (int(fields[0], 16), fields[1])
        for line in subprocess.check_output([nm, "--defined-only", "-C", elf], text=True).splitlines()
        if len(fields := line.split(maxsplit=2)) == 3
    }
    symbols = {name: address for name, (address, _) in entries.items()}
    image = pathlib.Path(firmware).read_bytes()
    base = 0x08008000
    assert 392 < len(image) <= 480 * 1024
    if sd_image:
        (update_path,) = sd_image
        update = pathlib.Path(update_path).read_bytes()
        assert update[:0x8000] == bytes(0x8000)
        assert update[0x8000:] == image
        model = {"coretx-x9e.bin": b"x9e", "coretx-pocket.bin": b"pocket"}[
            pathlib.Path(firmware).name]
        assert image[:1024].find(b"edgetx-" + model + b"-CoreTX\0") >= 392
    else:
        assert b"edgetx-" not in image[:1024]
    assert symbols["vector_table"] == base
    assert symbols["__bss_end"] <= symbols["__stack_limit"] < symbols["__stack_top"]
    ccm_start, ccm_end = symbols["__ccm_bss_start"], symbols["__ccm_bss_end"]
    assert ccm_start == 0x10000000
    assert ccm_start <= ccm_end <= ccm_start + 64 * 1024
    if crsf == "1":
        assert ccm_end - ccm_start >= int(cache_bytes)
        assert ccm_start <= symbols["coretx::firmware::crsf_parameter_pool"] < ccm_end
        dma_objects = [
            address for name, address in symbols.items()
            if ("CrsfHalfDuplex<" in name or "CrsfFullDuplex<" in name)
            and name.endswith(("::ring_", "::link_"))
        ]
        assert len(dma_objects) >= (4 if internal_crsf == "1" else 2)
        assert all(0x20000000 <= address < symbols["__stack_limit"] for address in dma_objects)
        discoveries = [
            address for name, address in symbols.items()
            if name.startswith("coretx::stm32f4::detail::discovery")
        ]
        assert len(discoveries) == int(discovery_count)
        assert all(0x20000000 <= address < symbols["__stack_limit"] for address in discoveries)
    else:
        assert ccm_start == ccm_end
    vectors = struct.unpack_from("<98I", image)
    assert vectors[0] == symbols["__stack_top"] == 0x20020000
    assert vectors[1] == symbols["Reset_Handler"] | 1
    for index, handler in enumerate(vectors[1:], 1):
        if index in {7, 8, 9, 10, 13}:
            assert handler == 0
        else:
            assert handler & 1 and base < handler < base + len(image)

    for irq, name in (
        (12, "DMA1_Stream1"), (14, "DMA1_Stream3"), (39, "USART3"),
        (16, "DMA1_Stream5"), (17, "DMA1_Stream6"), (38, "USART2"),
        (57, "DMA2_Stream1"), (69, "DMA2_Stream6"), (71, "USART6"),
        (37, "USART1"), (58, "DMA2_Stream2"), (70, "DMA2_Stream7"),
        (67, "OTG_FS"),
    ):
        symbol = f"{name}_IRQHandler"
        assert vectors[16 + irq] == symbols[symbol] | 1
        enabled = usb if irq == 67 else internal_crsf if irq in (37, 58, 70) else crsf
        if enabled == "1":
            assert entries[symbol][1] == "T"
            assert symbols[symbol] != symbols["Default_Handler"]
        else:
            assert entries[symbol][1] == "W"
            assert symbols[symbol] == symbols["Default_Handler"]


if __name__ == "__main__":
    main()
