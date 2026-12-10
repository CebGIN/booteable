#!/usr/bin/env bash
# Construye una ISO de prueba, la extrae con `booteable-image media` y arranca
# el medio resultante en QEMU. Es la comprobación de WP12:
#
#   uefi gpt fat32   arranca el BOOTX64.EFI copiado a una ESP GPT
#   uefi mbr fat32   arranca el BOOTX64.EFI copiado a una ESP MBR
#   bios mbr fat16   arranca SYSLINUX desde el MBR con FAT16
#   bios mbr fat32   arranca SYSLINUX desde el MBR con FAT32
#
# Uso: test-qemu-boot-media.sh IMAGE_BIN PYTHON BUILD_DIR FIRMWARE SCHEME FS
# Sale con 77 si faltan QEMU, OVMF o las herramientas para que CTest lo salte.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
IMAGE_BIN="${1:?falta el binario booteable-image}"
PYTHON="${2:?falta el intérprete de Python}"
BUILD="${3:?falta el directorio de compilación}"
FIRMWARE="${4:?falta uefi|bios}"
SCHEME="${5:?falta gpt|mbr}"
FS="${6:?falta fat32|fat16}"

ISO="$BUILD/wp12-boot.iso"
IMAGE="$BUILD/wp12-$FIRMWARE-$SCHEME-$FS.img"
LOG="$BUILD/wp12-$FIRMWARE-$SCHEME-$FS.log"

if [[ "$FIRMWARE" == "bios" ]]; then
    MARKER="BOOTEABLE-BIOS-OK"
else
    MARKER="BOOTEABLE-BOOT-OK"
fi

EFI="${EFI_FILE:-$BUILD/efi/BOOTX64.EFI}"
if [[ ! -f "$EFI" ]]; then
    echo "Falta '$EFI'. Compilá primero con: cmake --build build" >&2
    exit 1
fi

ISO_ARGS=(--output "$ISO" --efi "$EFI")
if [[ -f "$ROOT/assets/syslinux/memdisk" ]]; then
    ISO_ARGS+=(--memdisk "$ROOT/assets/syslinux/memdisk")
else
    ISO_ARGS+=(--no-bios)
fi
"$PYTHON" "$ROOT/tools/make-boot-iso.py" "${ISO_ARGS[@]}" >/dev/null

rm -f "$IMAGE"
"$IMAGE_BIN" media --iso "$ISO" --output "$IMAGE" --size-mb 64 \
    --scheme "$SCHEME" --target "$FIRMWARE" --fs "$FS" >/dev/null

BUILD_DIR="$BUILD" QEMU_TIMEOUT="${QEMU_TIMEOUT:-45}" \
    exec bash "$ROOT/tools/run-qemu.sh" --headless --image "$IMAGE" \
        --firmware "$FIRMWARE" --marker "$MARKER" --log "$LOG"
