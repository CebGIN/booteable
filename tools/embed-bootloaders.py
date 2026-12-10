#!/usr/bin/env python3
"""Incrusta los binarios de SYSLINUX en el preparador.

Se ejecuta en tiempo de compilación. La preparación del medio nunca invoca
`syslinux` ni lee archivos externos: el cargador BIOS viaja dentro del binario,
igual que BOOTX64.EFI.

Los archivos esperados en `assets/syslinux/` son:

    mbr.bin              440 B   código del MBR (mbr/mbr.bin)
    ldlinux.vbr.bin      512 B   boot sector de referencia del volumen
    ldlinux.sys.template 59 KiB  plantilla de ldlinux.sys ya parcheable
    ldlinux.c32          118 KiB módulo principal
    memdisk              26 KiB  módulo memdisk, para los medios de prueba

`ldlinux.sys.template` es una instalación de referencia de SYSLINUX 6.04: el
planificador reescribe el área de parches con el mapa de sectores real.
"""

from __future__ import annotations

import argparse
import hashlib
import struct
from pathlib import Path

MAGIC = 0x3EB202FE

ASSETS = {
    "ldlinux": ("ldlinux.sys.template", "kSyslinuxLdlinux"),
    "ldlinux_c32": ("ldlinux.c32", "kSyslinuxLdlinuxC32"),
    "memdisk": ("memdisk", "kSyslinuxMemdisk"),
    "mbr": ("mbr.bin", "kSyslinuxMbr"),
    "vbr": ("ldlinux.vbr.bin", "kSyslinuxVbr"),
}

HEADER = """\
// Generado por tools/embed-bootloaders.py. No editar a mano.
#ifndef BOOTEABLE_GENERATED_EMBEDDEDSYSLINUX_HPP
#define BOOTEABLE_GENERATED_EMBEDDEDSYSLINUX_HPP

#include <cstddef>

namespace booteable {{

{externs}
}} // namespace booteable

#endif // BOOTEABLE_GENERATED_EMBEDDEDSYSLINUX_HPP
"""

SOURCE = """\
// Generado por tools/embed-bootloaders.py. No editar a mano.
#include "EmbeddedSyslinux.hpp"

namespace booteable {{

{arrays}
}} // namespace booteable
"""


def byte_lines(data: bytes, width: int = 12) -> str:
    lines = []
    for start in range(0, len(data), width):
        chunk = data[start : start + width]
        lines.append("    " + ", ".join(f"0x{byte:02x}" for byte in chunk) + ",")
    return "\n".join(lines)


def validate(name: str, data: bytes) -> None:
    if not data:
        raise SystemExit(f"El binario SYSLINUX está vacío: {name}")
    if name == "mbr.bin" and len(data) != 440:
        raise SystemExit(f"mbr.bin debe medir 440 B, mide {len(data)}")
    if name == "ldlinux.vbr.bin":
        if len(data) != 512:
            raise SystemExit(
                f"ldlinux.vbr.bin debe medir 512 B, mide {len(data)}")
        if data[0:2] != b"\xeb\x58" or data[3:11] != b"SYSLINUX":
            raise SystemExit("ldlinux.vbr.bin no tiene la firma de SYSLINUX")
    if name == "ldlinux.sys.template":
        if len(data) < 1536:
            raise SystemExit("ldlinux.sys.template es demasiado pequeño")
        if struct.pack("<I", MAGIC) not in data:
            raise SystemExit("ldlinux.sys.template no tiene el área de parches")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--assets", required=True, type=Path)
    parser.add_argument("--output-dir", required=True, type=Path)
    args = parser.parse_args()

    args.output_dir.mkdir(parents=True, exist_ok=True)

    blobs: dict[str, tuple[bytes, str, str]] = {}
    externs: list[str] = []
    arrays: list[str] = []
    build_hashes: list[str] = []

    for key, (filename, symbol) in ASSETS.items():
        path = args.assets / filename
        data = path.read_bytes()
        validate(filename, data)
        digest = hashlib.sha256(data).hexdigest()
        build_hashes.append(digest[:12])
        blobs[key] = (data, symbol, digest)
        externs.append(f"extern const unsigned char {symbol}[];")
        externs.append(f"extern const std::size_t {symbol}Size;")
        externs.append(f'extern const char {symbol}Sha256[];')
        arrays.append(
            f"extern const unsigned char {symbol}[] = {{\n"
            f"{byte_lines(data)}\n}};\n")
        arrays.append(
            f"extern const std::size_t {symbol}Size = {len(data)}ull;\n")
        arrays.append(f'extern const char {symbol}Sha256[] = "{digest}";\n')

    build_id = hashlib.sha256(
        "".join(build_hashes).encode("ascii")).hexdigest()[:12]
    externs.append("extern const char kSyslinuxBuildId[];")
    arrays.append(f'extern const char kSyslinuxBuildId[] = "{build_id}";\n')

    (args.output_dir / "EmbeddedSyslinux.hpp").write_text(
        HEADER.format(externs="\n".join(externs)), encoding="utf-8")
    (args.output_dir / "EmbeddedSyslinux.cpp").write_text(
        SOURCE.format(arrays="\n".join(arrays)), encoding="utf-8")

    print(f"Incrustado SYSLINUX {build_id} desde {args.assets}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
