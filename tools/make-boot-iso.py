#!/usr/bin/env python3
"""Genera una ISO9660 mínima con cargadores reales para las pruebas de WP12.

No usa herramientas externas: escribe los descriptores, el árbol de directorios
y los archivos en posiciones deterministas. El objetivo es que
`booteable-image media` la extraiga y que QEMU arranque desde el medio:

    EFI/BOOT/BOOTX64.EFI   cargador UEFI real (si se pasa --efi)
    ISOLINUX/ISOLINUX.CFG  configuración BIOS que carga memdisk
    ISOLINUX/MEMDISK       módulo memdisk
    ISOLINUX/BOOT.IMG      imagen de floppy con el marcador serie
    README.TXT             archivo no relacionado con el arranque
"""

from __future__ import annotations

import argparse
import struct
from pathlib import Path

SECTOR = 2048
PVD_LBA = 16
TERMINATOR_LBA = 17
ROOT_LBA = 18
EFI_LBA = 19
EFI_BOOT_LBA = 20
ISOLINUX_LBA = 21
DATA_LBA = 32

BIOS_MARKER = b"BOOTEABLE-BIOS-OK\r\n"


def put_le16(data: bytearray, offset: int, value: int) -> None:
    struct.pack_into("<H", data, offset, value & 0xFFFF)


def put_le32(data: bytearray, offset: int, value: int) -> None:
    struct.pack_into("<I", data, offset, value & 0xFFFFFFFF)


def put_be16(data: bytearray, offset: int, value: int) -> None:
    struct.pack_into(">H", data, offset, value & 0xFFFF)


def put_be32(data: bytearray, offset: int, value: int) -> None:
    struct.pack_into(">I", data, offset, value & 0xFFFFFFFF)


def record(name: bytes, lba: int, size: int, directory: bool) -> bytes:
    length = 33 + len(name)
    if len(name) % 2 == 0:
        length += 1
    length = (length + 1) & ~1
    entry = bytearray(length)
    entry[0] = length
    put_le32(entry, 2, lba)
    put_be32(entry, 6, lba)
    put_le32(entry, 10, size)
    put_be32(entry, 14, size)
    entry[25] = 0x02 if directory else 0x00
    entry[32] = len(name)
    entry[33:33 + len(name)] = name
    return bytes(entry)


def dot(name: bytes, lba: int) -> bytes:
    return record(name, lba, SECTOR, True)


def make_boot_floppy() -> bytes:
    """Floppy de 1.44 MiB cuyo sector de arranque imprime el marcador."""
    code = bytearray()
    code += bytes([0xFA, 0x31, 0xC0, 0x8E, 0xD8])          # cli; xor ax,ax; ds
    code += bytes([0xBA, 0xF9, 0x03, 0x30, 0xC0, 0xEE])    # IER = 0
    code += bytes([0xBA, 0xFB, 0x03, 0xB0, 0x80, 0xEE])    # LCR DLAB
    code += bytes([0xBA, 0xF8, 0x03, 0xB0, 0x01, 0xEE])    # divisor bajo
    code += bytes([0xBA, 0xF9, 0x03, 0x30, 0xC0, 0xEE])    # divisor alto
    code += bytes([0xBA, 0xFB, 0x03, 0xB0, 0x03, 0xEE])    # 8N1
    message_offset = 0x40
    code += bytes([0xBE, (0x7C00 + message_offset) & 0xFF,
                   (0x7C00 + message_offset) >> 8])
    code += bytes([0xB9, len(BIOS_MARKER) & 0xFF,
                   len(BIOS_MARKER) >> 8])
    # lodsb; mov dx,0x3F8; out dx,al; loop -> vuelve a lodsb (desplazamiento
    # -7 desde el final de `loop`), no a `mov dx`.
    code += bytes([0xAC, 0xBA, 0xF8, 0x03, 0xEE, 0xE2, 0xF9])
    code += bytes([0xFA, 0xF4, 0xEB, 0xFD])                # cli; hlt; jmp
    if len(code) > message_offset:
        raise SystemExit("El sector de arranque BIOS no entra en 0x40 bytes")
    code += b"\x00" * (message_offset - len(code))
    code += BIOS_MARKER
    if len(code) > 510:
        raise SystemExit("El sector de arranque BIOS supera 510 bytes")
    code += b"\x00" * (510 - len(code))
    code += b"\x55\xAA"

    floppy = bytearray(1474560)
    floppy[0:len(code)] = code
    return bytes(floppy)


def build_iso(efi: bytes | None, memdisk: bytes | None) -> bytes:
    config = (
        b"DEFAULT boot\n"
        b"PROMPT 0\n"
        b"TIMEOUT 1\n"
        b"LABEL boot\n"
        b"  KERNEL /isolinux/memdisk\n"
        b"  APPEND initrd=/isolinux/boot.img\n"
    )

    files: list[tuple[str, bytes]] = []
    if efi is not None:
        files.append(("EFI/BOOT/BOOTX64.EFI", efi))
    if memdisk is not None:
        files.append(("ISOLINUX/ISOLINUX.CFG", config))
        files.append(("ISOLINUX/MEMDISK", memdisk))
        files.append(("ISOLINUX/BOOT.IMG", make_boot_floppy()))
    files.append(("README.TXT", b"ISO de pruebas de WP12\n"))

    locations: dict[str, tuple[int, int]] = {}
    lba = DATA_LBA
    for path, data in files:
        locations[path] = (lba, len(data))
        lba += (len(data) + SECTOR - 1) // SECTOR
    total_sectors = lba

    image = bytearray(total_sectors * SECTOR)

    def write(sector: int, data: bytes) -> None:
        offset = sector * SECTOR
        image[offset:offset + len(data)] = data

    # --- Volumen primario ---------------------------------------------------
    pvd = bytearray(SECTOR)
    pvd[0] = 1
    pvd[1:6] = b"CD001"
    pvd[6] = 1
    label = b"BOOTEABLE"
    pvd[40:40 + len(label)] = label
    for index in range(len(label), 32):
        pvd[40 + index] = 0x20
    put_le32(pvd, 80, total_sectors)
    put_le32(pvd, 84, total_sectors)
    put_le16(pvd, 120, 1)
    put_le16(pvd, 122, 1)
    put_le16(pvd, 128, SECTOR)
    put_le16(pvd, 130, SECTOR)
    put_le32(pvd, 140, 10)
    put_le32(pvd, 144, 10)
    put_le32(pvd, 148, 10)
    root = record(b"\x00", ROOT_LBA, SECTOR, True)
    pvd[156:156 + len(root)] = root
    write(PVD_LBA, bytes(pvd))

    terminator = bytearray(SECTOR)
    terminator[0] = 255
    terminator[1:6] = b"CD001"
    terminator[6] = 1
    write(TERMINATOR_LBA, bytes(terminator))

    # --- Directorios --------------------------------------------------------
    root_entries = bytearray()
    root_entries += dot(b"\x00", ROOT_LBA)
    root_entries += dot(b"\x01", ROOT_LBA)
    root_entries += record(b"EFI", EFI_LBA, SECTOR, True)
    root_entries += record(b"ISOLINUX", ISOLINUX_LBA, SECTOR, True)
    root_entries += record(b"README.TXT", *locations["README.TXT"][:1],
                           locations["README.TXT"][1], False)
    write(ROOT_LBA, bytes(root_entries))

    efi_entries = bytearray()
    efi_entries += dot(b"\x00", EFI_LBA)
    efi_entries += dot(b"\x01", ROOT_LBA)
    efi_entries += record(b"BOOT", EFI_BOOT_LBA, SECTOR, True)
    write(EFI_LBA, bytes(efi_entries))

    boot_entries = bytearray()
    boot_entries += dot(b"\x00", EFI_BOOT_LBA)
    boot_entries += dot(b"\x01", EFI_LBA)
    if "EFI/BOOT/BOOTX64.EFI" in locations:
        lba_efi, size_efi = locations["EFI/BOOT/BOOTX64.EFI"]
        boot_entries += record(b"BOOTX64.EFI", lba_efi, size_efi, False)
    write(EFI_BOOT_LBA, bytes(boot_entries))

    isolinux_entries = bytearray()
    isolinux_entries += dot(b"\x00", ISOLINUX_LBA)
    isolinux_entries += dot(b"\x01", ROOT_LBA)
    for name, path in (
        (b"ISOLINUX.CFG", "ISOLINUX/ISOLINUX.CFG"),
        (b"MEMDISK", "ISOLINUX/MEMDISK"),
        (b"BOOT.IMG", "ISOLINUX/BOOT.IMG"),
    ):
        if path in locations:
            entry_lba, entry_size = locations[path]
            isolinux_entries += record(name, entry_lba, entry_size, False)
    write(ISOLINUX_LBA, bytes(isolinux_entries))

    # --- Archivos -----------------------------------------------------------
    for path, data in files:
        entry_lba, _ = locations[path]
        write(entry_lba, data)

    return bytes(image)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--efi", type=Path,
                        help="BOOTX64.EFI real que se incluye en la ISO")
    parser.add_argument("--memdisk", type=Path,
                        help="módulo memdisk para el arranque BIOS")
    parser.add_argument("--no-bios", action="store_true",
                        help="omite ISOLINUX y sus archivos")
    args = parser.parse_args()

    efi = args.efi.read_bytes() if args.efi else None
    memdisk = None
    if not args.no_bios:
        if args.memdisk is None:
            parser.error("--memdisk es obligatorio salvo con --no-bios")
        memdisk = args.memdisk.read_bytes()

    image = build_iso(efi, memdisk)
    args.output.write_bytes(image)
    print(f"make-boot-iso: {args.output} ({len(image)} bytes)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
