#!/usr/bin/env bash
# Prueba funcional de `inspect`: ISO Linux determinista, imagen raw GPT y
# rechazo de rutas inválidas, sin root, red ni USB.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
IMAGE_BIN="${1:-$ROOT/build/booteable-image}"
PYTHON="${2:-python3}"
GENERATOR="${3:-$ROOT/tools/make-test-iso.py}"
WORK="${4:-$ROOT/build/inspect-cli-test}"

rm -rf "$WORK"
mkdir -p "$WORK"

fail() {
    echo "test-inspect-cli: $*" >&2
    exit 1
}

"$PYTHON" "$GENERATOR" --output "$WORK/test-linux.iso" --label INSPECT
ISO_OUTPUT="$("$IMAGE_BIN" inspect --image "$WORK/test-linux.iso")"
echo "$ISO_OUTPUT"

echo "$ISO_OUTPUT" | grep -q "Tipo: ISO9660" ||
    fail "no reconoció la ISO9660"
echo "$ISO_OUTPUT" | grep -q "Arranque: BIOS y UEFI" ||
    fail "no detectó el arranque BIOS y UEFI"
echo "$ISO_OUTPUT" | grep -q "Cargador UEFI: efi/boot/bootx64.efi" ||
    fail "no encontró el cargador UEFI"
echo "$ISO_OUTPUT" | grep -q "Cargador BIOS: isolinux/isolinux.bin" ||
    fail "no encontró el cargador BIOS"
echo "$ISO_OUTPUT" | grep -q "Joliet: sí" ||
    fail "no detectó Joliet"
echo "$ISO_OUTPUT" | grep -q "Límite por archivo FAT: 4294967295 bytes" ||
    fail "no informó el límite de archivo FAT"
if echo "$ISO_OUTPUT" | grep -q "Advertencias:"; then
    fail "la ISO válida no debería tener advertencias"
fi

"$PYTHON" "$GENERATOR" --raw-gpt --output "$WORK/raw-gpt.img"
RAW_OUTPUT="$("$IMAGE_BIN" inspect --image "$WORK/raw-gpt.img")"
echo "$RAW_OUTPUT"

echo "$RAW_OUTPUT" | grep -q "Tipo: imagen raw con GPT" ||
    fail "no reconoció la imagen GPT"
echo "$RAW_OUTPUT" | grep -q "Sector lógico: 512 bytes" ||
    fail "no detectó el sector lógico"
echo "$RAW_OUTPUT" | grep -q "requiere tamaño exacto: sí" ||
    fail "no advirtió el tamaño exacto de la GPT"

if "$IMAGE_BIN" inspect --image "$WORK/no-existe.iso" >/dev/null 2>&1; then
    fail "inspect aceptó una ruta inexistente"
fi
if "$IMAGE_BIN" inspect >/dev/null 2>&1; then
    fail "inspect aceptó una llamada sin --image"
fi

rm -rf "$WORK"
echo "test-inspect-cli: OK"
