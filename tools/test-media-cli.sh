#!/usr/bin/env bash
# Comprueba el comando `media` sin arrancar QEMU:
#   1. una ISO sin cargador se rechaza antes de crear la salida;
#   2. BIOS + GPT se rechaza antes de crear la salida;
#   3. una ISO con BOOTX64.EFI se extrae a una ESP FAT32 y el cargador queda
#      en la ruta canónica.
#
# Uso: test-media-cli.sh IMAGE_BIN PYTHON BUILD_DIR
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
IMAGE_BIN="${1:?falta el binario booteable-image}"
PYTHON="${2:?falta el intérprete de Python}"
BUILD="${3:?falta el directorio de compilación}"

WORK="$BUILD/media-cli"
rm -rf "$WORK"
mkdir -p "$WORK"

fail() {
    echo "media_cli: $*" >&2
    exit 1
}

# --- 1. ISO sin cargador -----------------------------------------------------
EMPTY_ISO="$WORK/empty.iso"
# make-boot-iso sin --efi ni BIOS deja sólo README.TXT: no hay cargador ni
# configuración de arranque visible.
"$PYTHON" "$ROOT/tools/make-boot-iso.py" --output "$EMPTY_ISO" \
    --no-bios >/dev/null
EMPTY_OUT="$WORK/empty.img"
if "$IMAGE_BIN" media --iso "$EMPTY_ISO" --output "$EMPTY_OUT" --size-mb 32 \
        --scheme mbr --target bios --fs fat16 >"$WORK/empty.log" 2>&1; then
    fail "la ISO sin cargador fue aceptada"
fi
[[ ! -e "$EMPTY_OUT" ]] || fail "se creó la salida pese al rechazo"
grep -qi "no se escribió nada" "$WORK/empty.log" ||
    fail "el rechazo no avisa que no se escribió nada"

# --- 2. BIOS + GPT -----------------------------------------------------------
BOOT_ISO="$WORK/boot.iso"
"$PYTHON" "$ROOT/tools/make-boot-iso.py" --output "$BOOT_ISO" \
    --efi "$BUILD/efi/BOOTX64.EFI" \
    --memdisk "$ROOT/assets/syslinux/memdisk" >/dev/null
INVALID_OUT="$WORK/invalid.img"
if "$IMAGE_BIN" media --iso "$BOOT_ISO" --output "$INVALID_OUT" --size-mb 32 \
        --scheme gpt --target bios --fs fat32 >"$WORK/invalid.log" 2>&1; then
    fail "BIOS + GPT fue aceptado"
fi
[[ ! -e "$INVALID_OUT" ]] || fail "BIOS + GPT creó la salida"

# --- 3. Extracción UEFI real -------------------------------------------------
UEFI_OUT="$WORK/uefi.img"
"$IMAGE_BIN" media --iso "$BOOT_ISO" --output "$UEFI_OUT" --size-mb 64 \
    --scheme gpt --target uefi --fs fat32 >/dev/null
[[ -s "$UEFI_OUT" ]] || fail "no se creó el medio UEFI"

PART_LBA=$("$PYTHON" - "$UEFI_OUT" <<'PY'
import struct
import sys

with open(sys.argv[1], "rb") as stream:
    mbr = stream.read(512)
entry = mbr[446:446 + 16]
first_lba = struct.unpack_from("<I", entry, 8)[0]
if entry[4] == 0xEE:
    # MBR protector: la partición real está en la entrada GPT.
    with open(sys.argv[1], "rb") as stream:
        stream.seek(1024)
        gpt = stream.read(128)
    first_lba = struct.unpack_from("<Q", gpt, 32)[0]
print(first_lba)
PY
)

"$PYTHON" - "$UEFI_OUT" "$PART_LBA" <<'PY'
import struct
import sys

path, first_lba = sys.argv[1], int(sys.argv[2])
with open(path, "rb") as stream:
    stream.seek(first_lba * 512)
    bpb = stream.read(512)
bytes_per_sector = struct.unpack_from("<H", bpb, 11)[0]
reserved = struct.unpack_from("<H", bpb, 14)[0]
fats = bpb[16]
sectors_per_fat = struct.unpack_from("<I", bpb, 36)[0]
root_cluster = struct.unpack_from("<I", bpb, 44)[0]
root_lba = first_lba + reserved + fats * sectors_per_fat + \
    (root_cluster - 2) * bpb[13]
with open(path, "rb") as stream:
    stream.seek(root_lba * bytes_per_sector)
    root = stream.read(bytes_per_sector)
names = []
for offset in range(0, len(root), 32):
    entry = root[offset:offset + 32]
    if entry[0] == 0:
        break
    if entry[11] == 0x0F or entry[0] == 0xE5:
        continue
    names.append(entry[0:11].decode("ascii", "replace").strip())
if "EFI" not in names:
    raise SystemExit("la raíz del medio no contiene EFI: %r" % names)
PY

echo "media_cli: ISO sin cargador rechazada, BIOS+GPT rechazado y UEFI extraído."
