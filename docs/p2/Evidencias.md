# Evidencias · Parte 2

Este documento registra las corridas de la parte 2. La parte 1 conserva sus
evidencias en `docs/p1/Evidencias.md` y queda cerrada con el tag `entrega-p1`.

## 1. Baseline de la parte 1

| Elemento | Valor |
|---|---|
| Commit/tag | `entrega-p1` |
| Fecha | (completar al ejecutar) |
| `cmake --build build` | (completar) |
| `ctest --test-dir build -j4` | (completar) |
| QEMU/OVMF | (completar) |

## 2. Corridas de la parte 2

### 2.1 Build y CTest

| Fecha | Commit | Comando | Resultado | Tiempo |
|---|---|---|---|---|
| 2026-12-09 | `2d8cccc` | `cmake --build build` | OK, sin warnings | — |
| 2026-12-09 | `2d8cccc` | `ctest --test-dir build -j4 --output-on-failure` | 24/24 OK (incluye QEMU/OVMF, Secure Boot y 4Kn) | 78.51 s |

### 2.2 Inspección de imágenes

| Imagen | Tamaño | Tipo | BIOS | UEFI | Resultado |
|---|---|---|---|---|---|
| `test-linux.iso` | | ISO9660 | | | |
| Debian netinst | | ISO9660 | | | |

### 2.3 Medios construidos

| Medio | Modo | Esquema | Arranque | FS | SHA-256 | Verificado |
|---|---|---|---|---|---|---|
| `build/media-linux-uefi.img` | ISO | GPT | UEFI | FAT32 | | |
| `build/media-linux-bios.img` | ISO | MBR | BIOS | FAT32 | | |
| `build/raw-linux.img` | Raw | Imagen | Detectado | Imagen | | |

### 2.4 QEMU

| Prueba | Firmware | Imagen | Resultado | Marcador |
|---|---|---|---|---|
| `qemu_boot_uefi_raw` | OVMF | | | |
| `qemu_boot_uefi_iso` | OVMF | | | |
| `qemu_boot_bios_raw` | SeaBIOS | | | |
| `qemu_boot_bios_iso` | SeaBIOS | | | |

### 2.5 Prueba física

| Caso | Equipo | USB | Resultado | Evidencia |
|---|---|---|---|---|
| P2-F01 Raw UEFI | | | | |
| P2-F02 Raw BIOS | | | | |
| P2-F03 ISO UEFI | | | | |
| P2-F04 ISO BIOS | | | | |
| P2-F08 Cancelación | | | | |
| P2-F09 Desconexión | | | | |

## 3. Plantilla de salida

```text
$ ./build/booteable-image inspect --image build/test-linux.iso
...

$ ./build/booteable-image prepare --device build/usb.img \
    --image build/test-linux.iso --mode iso --scheme gpt \
    --boot uefi --fs fat32 --label BOOTLAB --yes
...
```

## 4. Criterios

- La evidencia debe incluir el comando exacto y la salida relevante.
- Los hashes deben ser SHA-256 completos.
- Las capturas deben mostrar el firmware y el resultado del arranque.
- Un caso fallido se registra como fallido; no se omite.
- Las pruebas QEMU que se saltan por falta de firmware se indican como
  “saltadas”, no como aprobadas.

## 5. Pendientes

- [ ] Completar baseline P1.
- [ ] Ejecutar build y CTest P2.
- [ ] Generar fixtures.
- [ ] Ejecutar QEMU UEFI.
- [ ] Ejecutar QEMU BIOS.
- [ ] Probar ISO Linux extraída en UEFI.
- [ ] Probar ISO Linux extraída en BIOS.
- [ ] Registrar prueba física.
