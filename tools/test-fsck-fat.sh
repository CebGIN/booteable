#!/usr/bin/env bash
set -euo pipefail

if ! command -v fsck.vfat >/dev/null 2>&1; then
    echo "fsck.vfat no está disponible; se salta la comprobación."
    exit 77
fi

binary="$1"
directory="$2"

mkdir -p "$directory"
"$binary" --emit-fat-fixtures "$directory"

fsck.vfat -n "$directory/fat16.img"
fsck.vfat -n "$directory/fat32.img"
