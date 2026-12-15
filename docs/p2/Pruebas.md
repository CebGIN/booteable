# Pruebas · Parte 2

## 1. Estrategia

Se mantiene el esquema de la parte 1:

- `tests/TestHarness.hpp` con `CHECK` y `CHECK_EQ`;
- una suite por archivo `tests/test_*.cpp`;
- registro individual en CTest;
- `./build/booteable_tests <suite>` para ejecutar una sola;
- pruebas headless sin red, root ni USB real;
- QEMU opcional con código 77 si falta firmware.

Las pruebas nuevas no dependen de ISOs descargadas. Las fixtures se generan en
`build/` con Python y son deterministas.

## 2. Suites nuevas

| Suite | Tipo | Qué verifica |
|---|---|---|
| `image_probe` | unitaria | ISO9660, GPT, MBR, híbrida, firma UDF y soporte BIOS/UEFI |
| `iso9660` | unitaria | PVD, Joliet, Rock Ridge `NM`, rutas y colisiones |
| `el_torito` | unitaria | Catálogo, checksum, plataforma BIOS/UEFI |
| `fat16` | unitaria | BPB, FAT, LFN, clústeres, rápido/completo |
| `fat32_generic` | unitaria | FAT32, LFN, FSInfo, clústeres, límite 4 GiB − 1 |
| `file_tree` | unitaria | Nombres, colisiones, rutas inválidas |
| `fsck_fat` | opcional | `fsck.vfat -n` sobre fixtures FAT16/FAT32; se salta con 77 si falta |
| `partition_layout` | unitaria | MBR/GPT, alineación, solapamientos, tamaños |
| `media_builder` | integración | Construir, verificar y corromper un medio extraído |
| `media_verifier` | integración | Cubierta dentro de `media_builder`; no requiere suite separada |
| `boot_provisioner` | unitaria/integración | Plan UEFI y SYSLINUX, parches de `ldlinux.sys`, MBR/VBR y rechazos |
| `raw_flasher` | integración | Copia, sync, SHA-256, cola, corrupción, cancelación y desconexión |
| `runner_media` | integración | Despacho de los tres modos, pausa y extracción real |
| `boot_matrix` | unitaria | Matriz de compatibilidad y mensajes |
| `capacity` | unitaria | Espacio, overhead y archivos demasiado grandes |
| `prep_controller_p2` | integración | Hilos, pausa, cancelación y modos |
| `prepare_cli` | integración | Matriz y rechazos del CLI `prepare` sin root ni USB |
| `ui_flow_p2` | unitaria | Flujo unificado: imagen integrada como primera fuente, navegador, autodetección, rail, exportación y confirmación |
| `ui_scene_p2` | unitaria | Layouts 80×24 y 120×40 con rail plegado y desplegado |
| `media_cli` | integración | Rechazos de `media` y extracción UEFI real |

Implementadas en WP10: `file_tree`, `fat16` y `fat32_generic`. La suite
`fsck_fat` genera fixtures deterministas con `booteable_tests
--emit-fat-fixtures` y las pasa por `fsck.vfat -n`; no depende de red, root ni
USB. WP11 agrega `partition_layout` y `media_builder`; este último usa el
`FatBuilder`/`FatLayout` de WP10 y `MediaVerifier` para releer el medio.

### 2.1 Cobertura de WP11

`partition_layout`:

- GPT + UEFI con sector 512: LBA de la partición, tablas primarias y de
  respaldo, alineación a 1 MiB;
- MBR + BIOS con FAT16: partición activa, tipo `0x0E` y geometría;
- MBR + UEFI con FAT32: tipo `0x0C`;
- GPT con sector 4096: entradas y alineación;
- rechazo de BIOS + GPT, destino híbrido, GPT + FAT16 y medios inválidos;
- detección de solapamientos entre particiones y con las tablas GPT.

`media_builder`:

- construye un medio GPT + UEFI + FAT32 con archivos y LFN;
- construye un medio MBR + BIOS + FAT16 y otro MBR + UEFI + FAT32;
- relee y verifica MBR, GPT primaria y de respaldo, BPB, FAT, FSInfo, árbol de
  directorios, SHA-256 de archivos y manifiesto;
- altera un byte en MBR, GPT primaria, GPT de respaldo, FAT y contenido de un
  archivo, y exige que la verificación falle;
- comprueba que las combinaciones rechazadas no dejan archivo de salida.

### 2.2 Cobertura de WP12

`boot_provisioner`:

- plan UEFI: detecta `EFI/BOOT/BOOTX64.EFI`, valida la firma `MZ` y conserva la
  ruta canónica aunque la ISO use una carpeta distinta;
- rechazo de una ISO sin cargador UEFI y de un cargador que no es PE;
- rechazo de BIOS + GPT y de SYSLINUX sobre GPT;
- plan BIOS: `syslinux.cfg` adaptado, módulos y `ldlinux.sys` embebido;
- medio BIOS/FAT16 real: MBR con código de SYSLINUX, partición activa, VBR con
  salto/OEM/punteros y `0x55AA`;
- parche de `ldlinux.sys`: extensión contigua, sectores ADV, checksum que suma
  `0x3EB202FE` y verificación de la relectura;
- un plan de arranque fallido no crea el archivo de salida.

`media_cli`:

- una ISO sin cargador se rechaza y no deja archivo de salida;
- BIOS + GPT se rechaza y no deja archivo de salida;
- una ISO con `BOOTX64.EFI` se extrae a GPT/FAT32 y la raíz contiene `EFI`.

### 2.3 Cobertura de WP13

`raw_flasher`:

- copia y relectura con SHA-256 idéntico sobre un archivo regular;
- limpieza de la cola cuando el destino es mayor que la imagen;
- un byte alterado produce `VerificationFailed`;
- cancelación a mitad de escritura deja `Incomplete`;
- imagen mayor que el destino y tamaño exacto requerido se rechazan sin abrir;
- `ENODEV` a mitad de escritura produce `Disconnected`.

`runner_media`:

- `Raw` copia y verifica; `IsoExtract` construye, escribe y verifica por hashes
  de regiones;
- la pausa antes de abrir no toca el destino;
- un plan inválido se rechaza en `Validating` sin escribir.

### 2.4 Cobertura de WP15

Durante la integración de WP16 se corrigió una discrepancia: `prepare` rechazaba
el caso BIOS/MBR/FAT16 porque `ImageProbe` sólo marcaba soporte BIOS cuando veía
`isolinux.bin` o una entrada El Torito, mientras `SyslinuxBoot` instala SYSLINUX
desde los binarios incrustados y necesita únicamente `isolinux.cfg` visible en el
árbol ISO. La suite `image_probe` cubre ahora una ISO sin El Torito BIOS y sin
`isolinux.bin` pero con `isolinux.cfg`: informa soporte BIOS y aprueba la
validación del modo extracción. `prepare_cli` pasa con las cuatro combinaciones
válidas y el determinismo.

`prep_controller_p2`:

- `start_media` despacha el plan al runner; `Builtin` conserva el flujo P1;
- validación fallida no inicia el hilo;
- la pausa expone `waiting_for_continue()` y `continue_preparation()`;
- cancelar en la pausa da `Cancelled`; una escritura interrumpida da
  `Incomplete`;
- `inspect_image` e `image_candidates` entregan datos sin tocar hardware.

`prepare_cli`:

- cuatro combinaciones válidas de extracción sobre archivos regulares;
- raw sobre archivo regular con comparación byte a byte;
- rechazo de BIOS + GPT, ISO sin cargador, imagen mayor que el destino y
  falta de `--yes`, sin crear salida;
- corrupción del cargador en la ISO se rechaza antes de escribir;
- dos preparaciones iguales producen el mismo hash.

### 2.5 Cobertura de WP16

`ui_flow_p2` comprueba además que la imagen integrada es la primera fuente, que
el navegador entra y sube de carpeta, que una ISO autodetecta *Extraer ISO*, que
una imagen completa usa *Copiar en bruto* y que el rail solo exporta la imagen
integrada. También valida el formateador que alimenta la pantalla de progreso:

- las seis etapas nuevas de WP13 (`Inspecting`, `Planning`, `Partitioning`,
  `Formatting`, `Copying` y `ConfiguringBoot`) tienen etiqueta propia y no caen
  en `Desconocido`;
- `progress_step` las agrupa con `Building`, de modo que una etapa anterior se
  muestra completada cuando la UI ya escribe;
- `wizard_step_for_stage` las ubica en los pasos Detectar, Particionar o
  Formatear según corresponda.

La suite usa `FakePrepController`, igual que el resto de WP14, y no toca
hardware ni requiere QEMU.

## 3. Pruebas QEMU

| Prueba | Firmware | Qué demuestra |
|---|---|---|
| `qemu_boot` | OVMF | Carpetas ESP temporales con el EFI del build |
| `qemu_boot_image` | OVMF | Imagen GPT/FAT32 construida por `build` |
| `qemu_boot_4kn` | OVMF | La misma imagen con sector lógico 4096 |
| `qemu_boot_media_uefi_gpt_fat32` | OVMF | ISO extraída a GPT/FAT32 con UEFI |
| `qemu_boot_media_uefi_mbr_fat32` | OVMF | ISO extraída a MBR/FAT32 con UEFI |
| `qemu_boot_media_bios_mbr_fat16` | SeaBIOS | ISO extraída a MBR/FAT16 con SYSLINUX |
| `qemu_boot_media_bios_mbr_fat32` | SeaBIOS | ISO extraída a MBR/FAT32 con SYSLINUX |
| `qemu_secure_boot` | OVMF Secure Boot | El PE sin firma es bloqueado |

Reglas:

- Usar `RESOURCE_LOCK qemu_ovmf` para las que comparten firmware/log.
- Si falta OVMF, salir con 77.
- En BIOS no se requiere OVMF; si falta QEMU, salir con 77.
- Los medios BIOS usan el marcador `BOOTEABLE-BIOS-OK` y los UEFI
  `BOOTEABLE-BOOT-OK`.
- SeaBIOS suele estar disponible con QEMU; si falta, salir con 77.
- No descargar ISOs en CTest.
- Las pruebas con ISOs reales son opcionales y manuales.
- Las suites QEMU usan `BUILD_DIR` del build activo, no un `build/` fijo.
- En WSL el arranque OVMF puede superar 30 s; CTest define `QEMU_TIMEOUT=60`
  y `test-qemu-image.sh` respeta esa variable.

## 4. Fixtures

### 4.1 ISO Linux de prueba

`tools/make-test-iso.py` genera:

- ISO9660 + Joliet;
- Rock Ridge `NM` opcional;
- El Torito BIOS y UEFI;
- `EFI/BOOT/BOOTX64.EFI`;
- `isolinux/isolinux.bin`;
- `isolinux/isolinux.cfg`;
- módulos `.c32`;
- kernel/initrd de prueba;
- archivos de varios tamaños.

### 4.2 Imágenes de destino

- Archivo regular del tamaño exacto.
- Archivo regular mayor que la imagen para raw.
- Archivo con tablas GPT/MBR corruptas.
- Archivo con un byte alterado.

## 5. Matriz de pruebas

| Requerimiento | Suites |
|---|---|
| RF-P2-01 | `safety_policy`, `ui_flow_p2` |
| RF-P2-02 | `image_probe`, `iso9660`, `el_torito` |
| RF-P2-03 | `boot_matrix`, `prep_controller_p2`, `prepare_cli` |
| RF-P2-04 | `partition_layout`, `boot_matrix` |
| RF-P2-05 | `boot_matrix`, `qemu_boot_*` |
| RF-P2-06 | `fat16`, `fat32_generic` |
| RF-P2-07 | `fat16`, `fat32_generic` |
| RF-P2-08 | `boot_matrix`, `capacity`, `ui_flow_p2`, `prepare_cli` |
| RF-P2-09 | `capacity` |
| RF-P2-10 | `ui_flow_p2`, `ui_scene_p2` |
| RF-P2-11 | `media_builder`, `raw_flasher`, `runner_media`, `prepare_cli` |
| RF-P2-12 | `prep_controller_p2`, `ui_flow_p2` |
| RF-P2-13 | `prep_controller_p2`, `raw_flash` |
| RF-P2-14 | `media_verifier`, `raw_flasher`, `runner_media`, `prepare_cli` |
| RF-P2-15 | `boot_matrix`, `prep_controller_p2`, `prepare_cli` |
| RF-P2-16 | `qemu_boot_*`, `Prueba-fisica.md` |

## 6. Comandos

```bash
cmake -S . -B build
cmake --build build
ctest --test-dir build -j4 --output-on-failure

./build/booteable_tests partition_layout
./build/booteable_tests media_builder
./build/booteable_tests image_probe
./build/booteable_tests fat32_generic
./build/booteable_tests raw_flasher
./build/booteable_tests runner_media
./build/booteable_tests prep_controller_p2
./build/booteable_tests ui_flow_p2

# WP10
./build/booteable_tests file_tree
./build/booteable_tests fat16
./build/booteable_tests fat32_generic
ctest --test-dir build -R fsck_fat --output-on-failure

python3 tools/make-test-iso.py --output build/test-linux.iso
./build/booteable-image inspect --image build/test-linux.iso
./build/booteable-image prepare --device build/usb.img \
  --image build/test-linux.iso --mode iso --scheme mbr \
  --boot uefi --fs fat32 --yes
bash tools/test-prepare-cli.sh ./build/booteable-image python3 build
ctest --test-dir build -R prepare_cli --output-on-failure
```

## 7. Criterios transversales

- Sin red, sin root y sin USB real para las suites headless.
- Sin archivos grandes en el repositorio; usar `build/` o temporales.
- Ninguna prueba deja descriptores, montajes ni procesos.
- Las QEMU se serializan y se saltan si falta firmware.
- Las pruebas de corrupción alteran un byte y esperan fallo.
- Las pruebas de cancelación esperan `Incomplete`, nunca `Verified`.
- Las pruebas de seguridad esperan `Rejected` con motivo.

## 8. Evidencia

Cada corrida de aceptación se registra en `docs/p2/Evidencias.md` con:

- fecha y máquina;
- commit/tag;
- comandos;
- resultado de CTest;
- resultado de QEMU;
- hash de las imágenes;
- resultado de la prueba física.
