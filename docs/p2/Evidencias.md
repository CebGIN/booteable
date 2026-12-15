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
| 2026-12-10 | `7b3dd55` | `cmake --build build -j4` | OK, sin warnings | — |
| 2026-12-10 | `7b3dd55` | `ctest --test-dir build -j4 --output-on-failure` | 40/40 OK (WP8–WP12 integrados; incluye `boot_provisioner`, `media_cli`, los cuatro `qemu_boot_media_*`, QEMU/OVMF, Secure Boot y 4Kn) | 269.63 s |
| 2026-12-10 | `b27dd75` | `ctest --test-dir build -j4 --output-on-failure` | 36/36 OK en la rama de WP14 antes de integrar WP12/WP13 (agrega `ui_flow_p2` y `ui_scene_p2`) | 64.64 s |
| 2026-12-10 | `5eedf0c` | `ctest --test-dir build -j4 --output-on-failure` | 44/44 OK tras integrar WP12 y WP13 (incluye `ui_flow_p2`, `ui_scene_p2`, `boot_provisioner`, `raw_flasher`, `runner_media`, `media_cli`, los cuatro `qemu_boot_media_*`, QEMU/OVMF, Secure Boot y 4Kn) | 149.27 s |
| 2026-12-10 | `63768ca` | `ctest --test-dir build -j4 --output-on-failure` | 46/46 OK tras integrar WP15 y corregir el soporte BIOS desde configuración visible (incluye `prepare_cli`, `prep_controller_p2`, QEMU/OVMF, los cuatro `qemu_boot_media_*`, Secure Boot y 4Kn) | 140.53 s |
| 2026-12-10 | `7aa60d2` | `cmake -S . -B build-wp16-final -DCMAKE_BUILD_TYPE=Debug && cmake --build build-wp16-final -j4` | OK; sin avisos del compilador (sólo `clock skew` de `/mnt/c` en WSL) | — |
| 2026-12-10 | `7aa60d2` | `ctest --test-dir build-wp16-final -j4 --output-on-failure` | **46/46 OK** en la rama WP16 (base `main` con WP15 + fix BIOS), con los cambios WP16 de UI, la cobertura de etapas P2 en `ui_flow_p2` y la documentación; incluye `prepare_cli`, `prep_controller_p2`, los cuatro `qemu_boot_media_*`, QEMU/OVMF, Secure Boot y 4Kn | 323.58 s |
| 2026-12-10 | `95b4f8a` | `cmake --build build -j4` | OK, sin warnings | — |
| 2026-12-10 | `95b4f8a` | `ctest --test-dir build -j4 --output-on-failure` | **46/46 OK** sobre `main` (WP8–WP16 integrados; incluye `prepare_cli`, `prep_controller_p2`, los cuatro `qemu_boot_media_*`, QEMU/OVMF, Secure Boot y 4Kn) | 156.68 s |

La corrida `ad407fd` es la integración de WP9 + WP10 + WP11. `MediaImageBuilder`
usa el `FatBuilder`/`FatLayout` de WP10 y `MediaVerifier` de WP11; no queda una
segunda implementación de FAT.

La corrida `7b3dd55` integra WP12: 40 suites en verde, incluidos los cuatro
arranques de medios extraídos. Los dos únicos fallos intermedios fueron del
arnés de pruebas (contexto de WSL) y no de la compilación ni de los tests.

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

### 2.1.2 WP12

| Suite | Casos | Resultado |
|---|---|---|
| `boot_provisioner` | Plan UEFI con firma `MZ`, rechazo de ISO sin cargador y de BIOS+GPT, plan BIOS, medio FAT16, MBR/VBR, extensión y checksum de `ldlinux.sys` | OK |
| `media_cli` | ISO sin cargador rechazada, BIOS+GPT rechazado y extracción UEFI a GPT/FAT32 | OK |
| `qemu_boot_media_uefi_gpt_fat32` | OVMF arranca el medio extraído y emite `BOOTEABLE-BOOT-OK` | OK |
| `qemu_boot_media_uefi_mbr_fat32` | OVMF arranca el medio MBR y emite `BOOTEABLE-BOOT-OK` | OK |
| `qemu_boot_media_bios_mbr_fat16` | SeaBIOS arranca SYSLINUX/FAT16 y emite `BOOTEABLE-BIOS-OK` | OK |
| `qemu_boot_media_bios_mbr_fat32` | SeaBIOS arranca SYSLINUX/FAT32 y emite `BOOTEABLE-BIOS-OK` | OK |

Comandos:

```bash
cmake -S . -B build
cmake --build build -j4
./build/booteable_tests boot_provisioner
bash tools/test-media-cli.sh ./build/booteable-image python3 build
bash tools/test-qemu-boot-media.sh ./build/booteable-image python3 build \
  uefi gpt fat32
bash tools/test-qemu-boot-media.sh ./build/booteable-image python3 build \
  bios mbr fat16
```

Los binarios de `assets/syslinux/` se incrustan con
`tools/embed-bootloaders.py`; esta corrida no invocó el comando `syslinux`.

### 2.1.3 WP14

| Suite | Casos | Resultado |
|---|---|---|
| `ui_flow_p2` | Inspección y opciones dinámicas, raw, capacidad, motivos BIOS/GPT, confirmación obligatoria, pausa antes de escribir, cancelación incompleta, resultado verificado y etiquetas/mapeo de las seis etapas P2 | OK |
| `ui_scene_p2` | Escenas declarativas, widgets, layouts 80×24 y 120×40, confirmación y progreso dentro de los límites | OK |

La UI de WP14 se abría con `./build/booteable --p2`; desde la integración final
la entrada es única (`./build/booteable`) y el flag se ignora. El runner real de
WP13 atiende
`start_media`; las suites de WP14 usan `FakePrepController` para probar la UI sin
hardware. La entrada por defecto conserva el wizard de la parte 1.

### 2.1.4 WP13 y WP15

| Suite | Casos | Resultado |
|---|---|---|
| `raw_flasher` | Copia SHA-256, cola, corrupción, cancelación, tamaño exacto y `ENODEV` | OK |
| `runner_media` | Despacho de modos, pausa sin escritura y extracción verificada | OK |
| `prep_controller_p2` | Controlador con runner inyectado: despacho, pausa, cancelación e inspección | OK |
| `prepare_cli` | Matriz, raw, rechazos, corrupción del cargador y determinismo | OK (4 combinaciones de extracción + raw) |

Comandos:

```bash
cmake -S . -B build && cmake --build build -j4
ctest --test-dir build -R 'raw_flasher|runner_media|prep_controller_p2|prepare_cli' \
  --output-on-failure
ctest --test-dir build -j4 --output-on-failure
```

La integración de WP15 corrigió además `ImageProbe`: una ISO con
`isolinux.cfg`/`syslinux.cfg` visible declara soporte BIOS aunque no copie
`isolinux.bin`, porque la extracción instala SYSLINUX y reutiliza esa
configuración. La suite `image_probe` cubre el caso sin El Torito ni binario.

La corrida canónica previa a la integración se ejecutó en WSL Ubuntu 24.04 con
código `7aa60d2` (rama WP16) y registró 46/46 en verde. La corrida final sobre
`main` (`95b4f8a`) repitió 46/46 en 156,68 s. Durante la integración
`prepare_cli` falló en
`bios_mbr_fat16`: la validación de WP15 exigía un `isolinux.bin` visible, mientras
WP12 instala SYSLINUX desde los binarios incrustados y sólo necesita
`isolinux.cfg` en el árbol ISO. `ImageProbe` ahora marca como BIOS-compatible una
ISO con configuración visible y la suite quedó verde (sección 2.7).

### 2.2 Inspección de imágenes

| Imagen | Tamaño | Tipo | BIOS | UEFI | Resultado |
|---|---|---|---|---|---|
| `build-wp16-final/wp12-boot.iso` | 1 583 104 B | ISO9660 | Sí (`isolinux.cfg`) | Sí (`BOOTX64.EFI`) | Extraída en las cuatro combinaciones y arrancada en QEMU |
| `build-wp16-final/efi/BOOTX64.EFI` | 9 492 B | PE32+ EFI | — | Sí | Firma `MZ`, marcador `BOOTEABLE-BOOT-OK` |

SHA-256 de la fixture: `644f8d006257cd8d0c9139860532b9f89783f09dd689308004d71a6b6d36ef98`.
SHA-256 del EFI incrustado: `9aafbe5315be852655eaa919b3ee471c1455af3fc2852926305749e376f03292`.
Debian netinst no se usó: la fixture determinista cubre las mismas rutas sin red.

### 2.3 Medios construidos

| Medio | Modo | Esquema | Arranque | FS | SHA-256 | Verificado |
|---|---|---|---|---|---|---|
| `build-wp16-final/wp12-uefi-gpt-fat32.img` | ISO | GPT | UEFI | FAT32 | `e13fa02c3a8779ec87299539f046756a8f1557200bc76cf336c1ff258fb70ab0` | Sí |
| `build-wp16-final/wp12-uefi-mbr-fat32.img` | ISO | MBR | UEFI | FAT32 | `dd0c6e9026c62165cd373450a09c94b08980f88936d4770c7a7ba216a3a868f6` | Sí |
| `build-wp16-final/wp12-bios-mbr-fat16.img` | ISO | MBR | BIOS | FAT16 | `6251b6ecb3556eac3f64ce6224fc5ce0647bd86147410871b95ead2c6f7cd291` | Sí |
| `build-wp16-final/wp12-bios-mbr-fat32.img` | ISO | MBR | BIOS | FAT32 | `75f0f3efd7296ed7c3518d1dfffa4cea05680b6af6234099bd260a65917dde20` | Sí |

Los cuatro medios tienen 64 MiB y se construyeron con `booteable-image media`
desde la misma fixture; `prepare_cli` comprueba además el determinismo del
comando `prepare`.

### 2.4 QEMU

| Prueba | Firmware | Imagen | Resultado | Marcador |
|---|---|---|---|---|
| `qemu_boot` | OVMF | `build/esp` | OK | `BOOTEABLE-BOOT-OK` |
| `qemu_boot_image` | OVMF | `build/qemu-image-test.img` | OK | `BOOTEABLE-BOOT-OK` |
| `qemu_boot_4kn` | OVMF | `build/qemu-image-4kn.img` | OK | `BOOTEABLE-BOOT-OK` |
| `qemu_boot_media_uefi_gpt_fat32` | OVMF | `build/wp12-uefi-gpt-fat32.img` | OK | `BOOTEABLE-BOOT-OK` |
| `qemu_boot_media_uefi_mbr_fat32` | OVMF | `build/wp12-uefi-mbr-fat32.img` | OK | `BOOTEABLE-BOOT-OK` |
| `qemu_boot_media_bios_mbr_fat16` | SeaBIOS | `build/wp12-bios-mbr-fat16.img` | OK | `BOOTEABLE-BIOS-OK` |
| `qemu_boot_media_bios_mbr_fat32` | SeaBIOS | `build/wp12-bios-mbr-fat32.img` | OK | `BOOTEABLE-BIOS-OK` |

### 2.5 Prueba física

**Estado:** checklist listo en [`Prueba-fisica.md`](Prueba-fisica.md); ejecución
**pendiente en el laboratorio**. No se conectó ninguna USB física en este
entorno: primero pasaron las 46 suites headless y los cuatro arranques QEMU.

| Caso | Equipo | USB | Resultado | Evidencia |
|---|---|---|---|---|
| P2-F01 Raw UEFI | Laboratorio (pendiente) | Dedicada | Pendiente | Captura del menú UEFI |
| P2-F02 Raw BIOS | Laboratorio (pendiente) | Dedicada | Pendiente | Captura del firmware |
| P2-F03 ISO UEFI | Laboratorio (pendiente) | Dedicada | Pendiente | Captura del instalador |
| P2-F04 ISO BIOS | Laboratorio (pendiente) | Dedicada | Pendiente | Captura del menú SYSLINUX |
| P2-F08 Cancelación | Laboratorio (pendiente) | Dedicada | Pendiente | Resultado `Incompleto` |
| P2-F09 Desconexión | Laboratorio (pendiente) | Dedicada | Pendiente | Resultado `Desconectado` |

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

### 2.7 WP16 · Integración y entrega

| Elemento | Valor |
|---|---|
| Código verificado | `95b4f8a` (último commit de `main` con WP8–WP16 integrados) |
| Entrega | Tag anotado `entrega-p2` sobre la documentación final |
| Entorno | Linux 7.0.0, GCC 13.3, CMake, Python 3.12, QEMU 8.2.2 + OVMF 4M |
| Build | `cmake --build build -j4` → OK, sin warnings |
| CTest | `ctest --test-dir build -j4 --output-on-failure` → **46/46 OK**, 156,68 s |
| UEFI | `qemu_boot`, `qemu_boot_image`, `qemu_boot_4kn`, `qemu_boot_media_uefi_gpt_fat32`, `qemu_boot_media_uefi_mbr_fat32` → `BOOTEABLE-BOOT-OK` |
| BIOS | `qemu_boot_media_bios_mbr_fat16`, `qemu_boot_media_bios_mbr_fat32` → `BOOTEABLE-BIOS-OK` |
| Secure Boot | `qemu_secure_boot` → bloqueo del binario sin firma |
| Procesos | Sin procesos `booteable`/`qemu-system` tras la corrida |
| Montajes | Sin montajes con `booteable` |
| Descriptores | Sin descriptores de procesos `booteable` colgados |
| Diagrama P2 | Diferido según la prioridad de recorte 3 del plan |

Comprobación de limpieza ejecutada el 2026-12-10T09:30:11Z:

```text
PROCESOS:
MONTAJES DE BOOTEABLE:
DESCRIPTORES DE PROCESOS BOOTEABLE:
```

La prueba física P2 sigue pendiente de laboratorio y no se presenta como
realizada. El tag `entrega-p2` marca la documentación de entrega, no una prueba
física ejecutada.

### 2.8 UI unificada (post-entrega)

La entrada `./booteable` pasa a ser una sola TUI: destino + navegador de fuentes
con la imagen integrada como primera fila, autodetección ISO/raw, rail P1 y
exportación de la integrada. El wizard de tarjetas se conserva compilado y con
sus suites como regresión.

| Fecha | Elemento | Resultado |
|---|---|---|
| 2026-12-10 | `cmake --build build -j4` | OK, sin warnings |
| 2026-12-10 | `ctest --test-dir build -j4 --output-on-failure` | **46/46 OK** (159 s) |
| 2026-12-10 | `booteable_tests ui_flow_p2 ui_scene_p2` | OK con las pruebas nuevas de fuente integrada, navegación, autodetección y rail |
| 2026-12-10 | `booteable_tests prep_controller_p2` | OK con `browse_images`, filtros y ayudas de ruta |
| 2026-12-10 | `debian-13.8.0-amd64-netinst.iso` → `debian-uefi.img` (GPT/UEFI/FAT32, 2 GiB) | OK: 1030 archivos, `EFI/BOOT/BOOTX64.EFI`, 28 s |
| 2026-12-10 | `debian-13.8.0-amd64-netinst.iso` → `debian-bios.img` (MBR/BIOS/FAT32, 2 GiB) | OK: 1070 archivos, SYSLINUX, 28 s |
| 2026-12-10 | `alpine-standard-3.25.0-x86_64.iso` → `alpine-uefi.img` | OK: UEFI, 114 archivos |
| 2026-12-10 | extracción con `ulimit -n 256` | OK: el builder ya no abre un descriptor por archivo |

Las suites QEMU conservan sus marcadores (`BOOTEABLE-BOOT-OK`,
`BOOTEABLE-BIOS-OK`) y la prueba física sigue pendiente de laboratorio.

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
- [x] Ejecutar QEMU UEFI (WP12: GPT y MBR, `BOOTEABLE-BOOT-OK`).
- [x] Ejecutar QEMU BIOS (WP12: FAT16 y FAT32, `BOOTEABLE-BIOS-OK`).
- [x] Probar ISO Linux extraída en UEFI.
- [x] Probar ISO Linux extraída en BIOS.
- [x] Integrar WP15 y ejecutar las 46 suites (`7aa60d2` en la rama WP16).
- [x] Repetir las 46 suites sobre `main` integrado (`95b4f8a`).
- [x] Cubrir las etiquetas de las etapas P2 en `ui_flow_p2` y repetir la
      corrida completa.
- [x] Documentar arranque UEFI y BIOS y cerrar el plan WP16.
- [x] Verificar que no quedan procesos, montajes ni descriptores.
- [x] Marcar la entrega con el tag `entrega-p2`.
- [x] Unificar la UI y repetir las 46 suites (2026-12-10).
- [ ] Registrar prueba física en laboratorio (checklist listo).
