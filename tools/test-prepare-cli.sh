#!/usr/bin/env bash
# Comprueba el comando `prepare` sin root ni USB real:
#   1. los cuatro casos válidos de la matriz de extracción;
#   2. raw sobre un archivo regular;
#   3. rechazos que no crean salida;
#   4. corrupción del cargador en la ISO;
#   5. dos preparaciones iguales producen el mismo hash.
#
# Uso: test-prepare-cli.sh IMAGE_BIN PYTHON BUILD_DIR
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
IMAGE_BIN="${1:?falta el binario booteable-image}"
PYTHON="${2:?falta el intérprete de Python}"
BUILD="${3:?falta el directorio de compilación}"

WORK="$BUILD/prepare-cli"
rm -rf "$WORK"
mkdir -p "$WORK"

fail() {
    echo "prepare_cli: $*" >&2
    exit 1
}

ISO="$WORK/boot.iso"
"$PYTHON" "$ROOT/tools/make-boot-iso.py" --output "$ISO" \
    --efi "$BUILD/efi/BOOTX64.EFI" \
    --memdisk "$ROOT/assets/syslinux/memdisk" >/dev/null

EMPTY_ISO="$WORK/empty.iso"
"$PYTHON" "$ROOT/tools/make-boot-iso.py" --output "$EMPTY_ISO" \
    --no-bios >/dev/null

# --- 1. Matriz válida de extracción -------------------------------------------
prepare_ok() {
    local name="$1"
    shift
    local out="$WORK/$name.img"
    if ! "$IMAGE_BIN" prepare --device "$out" --image "$ISO" --size-mb 64 \
            "$@" --yes >"$WORK/$name.log" 2>&1; then
        cat "$WORK/$name.log" >&2
        fail "prepare $name falló"
    fi
    grep -q "VERIFICADO" "$WORK/$name.log" ||
        fail "prepare $name no terminó verificado"
    [[ -s "$out" ]] || fail "prepare $name no creó la salida"
}

prepare_ok uefi_gpt_fat32 --mode iso --scheme gpt --boot uefi --fs fat32
prepare_ok uefi_mbr_fat32 --mode iso --scheme mbr --boot uefi --fs fat32
prepare_ok bios_mbr_fat16 --mode iso --scheme mbr --boot bios --fs fat16
prepare_ok bios_mbr_fat32 --mode iso --scheme mbr --boot bios --fs fat32

# --- 2. Raw sobre archivo regular -------------------------------------------
RAW_IMAGE="$WORK/raw.img"
"$PYTHON" - "$RAW_IMAGE" <<'PY'
import sys
chunk = bytes(index % 251 for index in range(4096))
with open(sys.argv[1], "wb") as output:
    for _ in range(2048):
        output.write(chunk)
PY
RAW_OUT="$WORK/raw-target.img"
"$IMAGE_BIN" prepare --device "$RAW_OUT" --image "$RAW_IMAGE" --mode raw \
    --size-mb 16 --yes >"$WORK/raw.log" 2>&1 ||
    fail "prepare raw falló"
grep -q "VERIFICADO" "$WORK/raw.log" || fail "prepare raw no verificó"
"$PYTHON" - "$RAW_IMAGE" "$RAW_OUT" <<'PY'
import sys
with open(sys.argv[1], "rb") as source:
    expected = source.read()
with open(sys.argv[2], "rb") as target:
    actual = target.read(len(expected))
if actual != expected:
    raise SystemExit("la copia raw no coincide con la imagen")
PY

# --- 3. Rechazos sin crear salida -------------------------------------------
reject() {
    local name="$1"
    shift
    local out="$WORK/reject-$name.img"
    if "$IMAGE_BIN" prepare --device "$out" "$@" >"$WORK/reject-$name.log" 2>&1; then
        fail "$name fue aceptado"
    fi
    [[ ! -e "$out" ]] || fail "$name creó la salida pese al rechazo"
}

reject bios_gpt --image "$ISO" --mode iso --scheme gpt --boot bios \
    --fs fat32 --size-mb 64 --yes
reject no_loader --image "$EMPTY_ISO" --mode iso --scheme gpt --boot uefi \
    --fs fat32 --size-mb 64 --yes
reject too_small --image "$RAW_IMAGE" --mode raw --size-mb 4 --yes
reject no_confirmation --image "$ISO" --mode iso --scheme gpt --boot uefi \
    --fs fat32 --size-mb 64

# --- 4. Corrupción del cargador en la ISO -----------------------------------
BAD_ISO="$WORK/corrupt.iso"
cp "$ISO" "$BAD_ISO"
"$PYTHON" - "$BAD_ISO" <<'PY'
import sys
with open(sys.argv[1], "r+b") as image:
    image.seek(32 * 2048)
    image.write(b"XX")
PY
reject corrupt_loader --image "$BAD_ISO" --mode iso --scheme gpt --boot uefi \
    --fs fat32 --size-mb 64 --yes

# --- 5. Determinismo ---------------------------------------------------------
prepare_ok deterministic --mode iso --scheme gpt --boot uefi --fs fat32
"$PYTHON" - "$WORK/uefi_gpt_fat32.img" "$WORK/deterministic.img" <<'PY'
import hashlib
import sys

hashes = []
for path in sys.argv[1:]:
    with open(path, "rb") as image:
        hashes.append(hashlib.sha256(image.read()).hexdigest())
if hashes[0] != hashes[1]:
    raise SystemExit("dos preparaciones distintas no son deterministas")
PY

echo "prepare_cli: matriz, raw, rechazos, corrupción y determinismo verificados."
