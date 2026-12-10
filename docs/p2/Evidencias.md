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
| 2026-12-10 | `dcaff7d` | `cmake --build build` | OK, sin warnings | — |
| 2026-12-10 | `dcaff7d` | `ctest --test-dir build -j4 --output-on-failure` | 28/28 OK (incluye `file_tree`, `fat16`, `fat32_generic`, `fsck_fat`, QEMU/OVMF, Secure Boot y 4Kn) | 78.03 s |
| 2026-12-10 | `49b6695` + `b49e2e3` | `cmake -S . -B build-wp11 -DCMAKE_BUILD_TYPE=Debug && cmake --build build-wp11 -j4` | OK, sin warnings | — |
| 2026-12-10 | `b49e2e3` | `ctest --test-dir build-wp11 -j4 --output-on-failure` | 26/26 OK (incluye `partition_layout`, `media_builder`, QEMU/OVMF, Secure Boot y 4Kn) | 214.88 s |
| 2026-12-10 | `ad407fd` | `cmake --build build` | OK, sin warnings | — |
| 2026-12-10 | `ad407fd` | `ctest --test-dir build -j4 --output-on-failure` | 34/34 OK (WP9 + WP10 + WP11 integrados; incluye `inspect_cli`, `fsck_fat`, `partition_layout`, `media_builder`, QEMU/OVMF, Secure Boot y 4Kn) | 67.57 s |
| 2026-12-10 | `b27dd75` | `cmake --build build` | OK, sin warnings | — |
| 2026-12-10 | `b27dd75` | `ctest --test-dir build -j4 --output-on-failure` | 36/36 OK (agrega `ui_flow_p2` y `ui_scene_p2`; incluye QEMU/OVMF, Secure Boot y 4Kn) | 64.64 s |

La corrida `ad407fd` es la integración de WP9 + WP10 + WP11. `MediaImageBuilder`
usa el `FatBuilder`/`FatLayout` de WP10 y `MediaVerifier` de WP11; no queda una
segunda implementación de FAT.

### 2.1.2 WP14

| Suite | Casos | Resultado |
|---|---|---|
| `ui_flow_p2` | Inspección y opciones dinámicas, raw, capacidad, motivos BIOS/GPT, confirmación obligatoria, pausa antes de escribir, cancelación incompleta y resultado verificado | OK |
| `ui_scene_p2` | Escenas declarativas, widgets, layouts 80×24 y 120×40, confirmación y progreso dentro de los límites | OK |

La UI simple se abre con `./build/booteable --p2`. Hasta que WP13 implemente
`start_media` en el runner real, el flujo de selección y confirmación se prueba
con `FakePrepController`; el intento con el controlador real devuelve un error
explícito antes de tocar la USB.

### 2.1.1 WP11

| Suite | Casos | Resultado |
|---|---|---|
| `partition_layout` | GPT/MBR, sectores 512 y 4096, alineación a 1 MiB, GPT de respaldo, rechazos y solapamientos | OK |
| `media_builder` | GPT+UEFI+FAT32, MBR+BIOS+FAT16, MBR+UEFI+FAT32, LFN, relectura y corrupción de MBR/GPT/FAT/archivo | OK |

Comandos:

```bash
cmake -S . -B build-wp11 -DCMAKE_BUILD_TYPE=Debug
cmake --build build-wp11 -j4
./build-wp11/booteable_tests partition_layout media_builder
ctest --test-dir build-wp11 -j4 --output-on-failure
```

Los QEMU de esta corrida usan `BUILD_DIR=build-wp11` y `QEMU_TIMEOUT=60`
inyectados por CTest; sin esos valores el `build/` fijo y el límite de 30 s
producían falsos negativos en WSL.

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

### 2.6 Fixtures FAT (WP10)

Generadas con `./build/booteable_tests --emit-fat-fixtures build/fat-fixtures`.
Las fixtures son deterministas y no se versionan.

| Fixture | FS | Tamaño | SHA-256 | `fsck.vfat -n` |
|---|---|---|---|---|
| `build/fat-fixtures/fat16.img` | FAT16 | 4 MiB | `a3e20201097607c6d6afcf3e8f62d344304b03d859c109fb0c1340f6f8815fdb` | 0 errores |
| `build/fat-fixtures/fat32.img` | FAT32 | 40 MiB | `455fa24a63d51d7ef2f990f9b84e019561030c1ea7b6174ec51ea629254b0e67` | 0 errores |

Salida de referencia:

```text
$ fsck.vfat -n build/fat-fixtures/fat16.img
build/fat-fixtures/fat16.img: 9 files, 10/8064 clusters

$ fsck.vfat -n build/fat-fixtures/fat32.img
build/fat-fixtures/fat32.img: 9 files, 11/80628 clusters
```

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
- [x] Ejecutar build y CTest P2 (WP10: 28/28, 78.03 s).
- [x] Generar fixtures FAT16/FAT32 y comprobarlas con `fsck.vfat -n`.
- [ ] Ejecutar QEMU UEFI.
- [ ] Ejecutar QEMU BIOS.
- [ ] Probar ISO Linux extraída en UEFI.
- [ ] Probar ISO Linux extraída en BIOS.
- [ ] Registrar prueba física.
