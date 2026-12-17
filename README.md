# booteable · Preparador de medios USB booteables

**English summary:** booteable is a Linux desktop TUI tool for preparing bootable USB drives. Part 1 builds a USB with its own EFI boot program and no operating system; part 2 extends it to write full disk images and extract files from OS ISOs, choosing MBR/GPT, BIOS/UEFI and FAT16/FAT32. The project includes a QA-tested UEFI bootloader, headless CLI tools, automated tests and QEMU boot scripts, and its interface is built with GuayabaTUIEngine.

Herramienta de escritorio (TUI) para Linux que prepara memorias USB booteables.
La **parte 1** construye una USB con un **programa de arranque propio** y sin
sistema operativo. La **parte 2** extiende el preparador para escribir imágenes
completas y para extraer archivos de ISOs de sistemas operativos, eligiendo
MBR/GPT, BIOS/UEFI y sistema de archivos.

El proyecto tiene dos mitades que se diseñan y prueban por separado:

| Mitad | Qué es | Dónde corre |
|---|---|---|
| **Preparador** | Aplicación TUI que construye la imagen GPT/FAT32, la escribe en la USB y la verifica | Linux, con el SO en ejecución |
| **Programa de arranque** | Aplicación EFI (`BOOTX64.EFI`) que usa los servicios de UEFI | Firmware UEFI, sin SO |

Proyecto de la materia Sistemas Operativos. Interfaz construida con
[GuayabaTUIEngine](https://github.com/CebGIN/GuayabaTUIEngine).

## Estado

### Parte 1 · cerrada

**WP0, WP1, WP2, WP3a, WP3b, WP4a, WP4b y WP5 implementados.** El estado de
entrega de la parte 1 quedó marcado con el tag anotado **`entrega-p1`**. La
prueba física P9 queda documentada y pendiente de ejecución en el laboratorio.

- **WP1** entrega la aplicación EFI completa: mensaje fijo, colores, salida por
  consola y puerto serie, espera de tecla con límite, apagado limpio con
  `ResetSystem(EfiResetShutdown)` y marcador `BOOTEABLE-BOOT-OK`.
- **WP2** entrega la construcción de la imagen GPT/FAT32: MBR protector, GPT
  primaria y de respaldo, ESP FAT32 con `EFI/BOOT/BOOTX64.EFI`, CRC32, SHA-256,
  verificación por regiones y CLI `build`/`verify` para sectores de 512 y 4096.
  La imagen es dispersa y determinista.
- **WP3a** entrega la enumeración real desde sysfs (`/sys/block`, modelo, serie,
  tamaño, transporte, `by-id`, particiones y montajes) y la política de seguridad
  pura, probada con fixtures y sin hardware.
- **WP3b** entrega el desmontaje controlado, el escritor POSIX, los fakes y el
  comando `flash`, que valida identidad y geometría, desmonta, abre con `O_EXCL`,
  escribe, sincroniza y relee el manifiesto por regiones.
- **WP4a** entrega las escenas navegables de la TUI (`RailScene`, `MainScene`,
  `StepScene`, `ConfirmScene`, `ResultScene`), el formato de
  tamaños/hashes/estados y el flujo completo contra `FakePrepController`, con
  layout apilado a 80×24 y de dos columnas a 120×40.
- **WP4b** entrega `PrepController`, con hilo de trabajo y cancelación, y
  `PrepRunner`, que construye la imagen, desmonta, escribe, sincroniza y verifica
  sobre datos reales. La TUI usa el controlador real desde `main`; sin `root` se
  puede enumerar y exportar, pero la escritura queda deshabilitada con el mensaje
  de privilegios.
- **WP5** cierra la integración: las suites se ejecutan por separado en CTest,
  la validación aplica la misma reducción automática de ESP que el constructor
  de imagen, las pruebas QEMU no comparten OVMF en paralelo y la evidencia,
  el checklist físico y el guion de demo quedan en `docs/`.

La CLI sigue disponible para construir, verificar y escribir imágenes de forma
headless. Desde la integración de la parte 2, `./build/booteable` abre una única
TUI que incluye la imagen integrada como una fuente más; el wizard de tarjetas
de la parte 1 queda como código y suites de regresión. El flujo completo de la
TUI está probado contra `FakePrepController` y contra el controlador real con
archivos regulares; la única prueba que necesita hardware es P9.

### Parte 2 · WP8–WP16 entregados

La documentación de la segunda parte vive en [`docs/p2/`](docs/p2/README.md).
El alcance aprobado incluye:

- modo **Integrado P1** para conservar la entrega anterior;
- **escritura en bruto** de imágenes completas;
- **extracción desde ISO** con MBR/GPT, BIOS/UEFI y FAT16/FAT32;
- arranque BIOS con **SYSLINUX embebido** en MBR;
- arranque UEFI desde GPT o MBR con volumen FAT;
- **Windows y exFAT fuera del alcance**; raw copia cualquier imagen completa;
- validación de capacidad, límite de archivos y combinaciones incompatibles;
- confirmación, progreso, cancelación, sincronización y verificación.

La implementación se completó en los paquetes **WP8–WP16** y quedó marcada con
el tag anotado **`entrega-p2`**. WP8 (contratos), WP9 (inspección e ISO9660),
WP10 (FAT16/FAT32), WP11 (particiones y medio), WP12 (UEFI y SYSLINUX), WP13
(runner, raw y controlador), WP14 (UI simple), WP15 (CLI `prepare` y suites) y
WP16 (integración, evidencias y entrega) están cerrados. Las combinaciones no
soportadas, como BIOS + GPT o una ISO sin cargador del destino, se rechazan con
un motivo concreto antes de escribir.

**WP8** dejó los contratos y la validación de la matriz. **WP9** agrega
`ImageProbe`, ISO9660 con Joliet/Rock Ridge `NM`, El Torito y la CLI `inspect`.
**WP10** agrega el árbol de archivos y los volúmenes FAT reales: `FileTree`,
`FatLayout`, `FatBuilder` y `FsVerifier`, con FAT16/FAT32, LFN, clúster
configurable, formato rápido/completo, progreso, cancelación y verificación de
BPB, FAT, directorios, contenido y SHA-256. **WP11** agrega `PartitionLayout`,
MBR/GPT, `MediaImageBuilder` y `MediaVerifier` para construir y releer una
imagen extraída completa. **WP12** agrega el arranque: `BootProvisioner` copia
`EFI/BOOT/BOOTX64.EFI` para UEFI o instala SYSLINUX en MBR, boot sector y
`ldlinux.sys` para BIOS; los binarios viajan en `assets/syslinux/` y se
incrustan en la compilación, sin invocar `syslinux` en runtime. Las suites nuevas
cubren inspección, árbol de archivos, FAT, particiones, medio y planificador de
arranque; `fsck_fat` comprueba las fixtures FAT con `fsck.vfat` cuando la
herramienta está disponible.

**WP13** unifica los modos `Builtin`, `Raw` e `IsoExtract` en `PrepRunner` y
agrega `RawImageFlasher`/`MediaImageFlasher`, con pausa antes de escribir, hilo,
cancelación y verificación por SHA-256. **WP14** agrega las pantallas de
selección, confirmación y progreso/resultado. **WP15** agrega el comando
`prepare` de la CLI para reproducir los tres modos sobre archivos regulares, sin
root ni USB, y las suites `prep_controller_p2` y `prepare_cli`. **WP16** integra
WP15 en `main`, corrige la detección BIOS con SYSLINUX incrustado, cubre las
etapas P2 en el formateador de la UI y registra la entrega en
`docs/p2/Evidencias.md`.

La entrada es ahora **una sola TUI unificada**: `./build/booteable` abre el
selector de destino y de fuente, y la **imagen integrada BOOTEABLE** es la
primera opción del navegador de imágenes. Las ISOs y las imágenes completas
comparten la misma confirmación, pausa, progreso y resultado. El rail de la
parte 1 sigue disponible (`F5`, `F8`, `F9`, `F10`); la exportación `F8` aplica
solo a la imagen integrada. El wizard de tarjetas de la parte 1 se conserva
compilado y con sus suites como regresión, pero ya no es la entrada. La corrida
final fue **46/46 en verde** en WSL, con arranques UEFI y BIOS en QEMU; la
prueba física queda documentada como pendiente de laboratorio.

La ruta de la **parte 1** es **UEFI x86_64** con tabla **GPT** y una **ESP
FAT32** que contiene `\EFI\BOOT\BOOTX64.EFI`. Es la ruta que el equipo de prueba
admite y la que permite un arranque reproducible en QEMU con OVMF antes de tocar
una USB física. La parte 2 agrega MBR, BIOS y extracción desde ISO.

| Documento | Contenido |
|---|---|
| [`docs/README.md`](docs/README.md) | Índice general: documentación compartida, parte 1 y parte 2 |
| [`docs/Glosario.md`](docs/Glosario.md) | Términos de UEFI, particiones, FAT32, ISO y de la interfaz |
| [`docs/diagrama.drawio`](docs/diagrama.drawio) | Componentes, clases, secuencia, estados y leyenda UML |
| [`docs/p1/README.md`](docs/p1/README.md) | Índice de la parte 1 |
| [`docs/p1/Requerimientos.md`](docs/p1/Requerimientos.md) | Enunciado, requerimientos derivados y pruebas exigidas |
| [`docs/p1/Arquitectura.md`](docs/p1/Arquitectura.md) | ADRs, componentes, modelo, formato de imagen, seguridad, UI y pruebas |
| [`docs/p1/Plan-de-trabajo.md`](docs/p1/Plan-de-trabajo.md) | Paquetes de trabajo, responsabilidades y criterios de salida |
| [`docs/p1/Evidencias.md`](docs/p1/Evidencias.md) | Resultados de build, CTest, imágenes y QEMU/OVMF |
| [`docs/p1/Prueba-fisica.md`](docs/p1/Prueba-fisica.md) | Checklist de P9 en el equipo de laboratorio |
| [`docs/p1/Guion-demo.md`](docs/p1/Guion-demo.md) | Guion de la demo y resultados esperados |
| [`docs/p2/README.md`](docs/p2/README.md) | Índice de la parte 2: alcance, arquitectura, matriz, plan y pruebas |
| [`docs/p2/Prueba-fisica.md`](docs/p2/Prueba-fisica.md) | Checklist P2 para el laboratorio (pendiente de ejecución) |
| [`docs/p2/Guion-demo.md`](docs/p2/Guion-demo.md) | Guion de la demo y reproducción headless |
| [`docs/p2/Evidencias.md`](docs/p2/Evidencias.md) | Build, CTest 46/46, QEMU UEFI/BIOS y hashes de la entrega |

## Requisitos

- Linux x86_64 (el preparador usa `sysfs`, `ioctl` de bloque, `umount2` y `open`
  con `O_EXCL`).
- CMake 3.20 o superior.
- Compilador con C++17.
- `x86_64-w64-mingw32-gcc/g++` para construir la aplicación EFI.
- Python 3.8 o superior, para generar el EFI incrustado en tiempo de compilación.
- Para la parte 2 no hace falta instalar SYSLINUX: los binarios de
  `assets/syslinux/` viajan en el repositorio y se incrustan al compilar. El
  paquete `syslinux`/`syslinux-common` solo se necesita para regenerar esos
  binarios.
- Git, para el submódulo del motor.
- Opcional: QEMU + OVMF para la prueba virtual.
- Opcional: `draw.io` 24 o superior para editar/exportar el diagrama.

## Compilar

```bash
git submodule update --init --recursive
cmake -S . -B build
cmake --build build

# Para extraer ISOs grandes conviene un build optimizado (también es el default
# cuando no se especifica CMAKE_BUILD_TYPE):
#   cmake -S . -B build -DCMAKE_BUILD_TYPE=Release

# Presupuesto de WP5: reparte las suites entre cuatro núcleos.
ctest --test-dir build -j4 --output-on-failure

# Equivalente con target de CMake.
cmake --build build --target check
```

Targets:

| Target | Descripción |
|---|---|
| `booteable_core` | Núcleo headless: dominio, contratos, fake, CRC32/SHA-256, imagen y EFI incrustado |
| `booteable_ui` | Escenas de la TUI sobre Guayaba |
| `booteable` | Aplicación TUI |
| `booteable-image` | CLI headless para construir, verificar y escribir una imagen |
| `bootx64_efi` | Aplicación EFI que arranca el firmware |
| `booteable_tests` | Suites headless registradas en CTest |
| `check` | Atajo que ejecuta `ctest -j4 --output-on-failure` |

La aplicación EFI se compila con el *cross-compiler* de MinGW-w64
(`-ffreestanding -nostdlib -Wl,--subsystem,10`) y se **incrusta** en el
preparador como un arreglo de bytes. `tools/embed-efi.py` genera el arreglo, su
tamaño y el SHA-256 en `build/generated/EmbeddedBootImage.cpp`. Así el binario de
la TUI es autocontenido y no depende de encontrar `BOOTX64.EFI` en el disco.

La imagen se crea como archivo disperso del tamaño del destino y solo se
escriben las regiones con contenido (MBR, GPT, ESP y GPT de respaldo). Preparar
una USB de 64 GB no reserva 64 GB en RAM: el preparador escribe únicamente esas
regiones, salteando los huecos, y la verificación compara únicamente esas
regiones mediante un manifiesto de hashes.

La CLI permite elegir etiqueta y tamaño de ESP con `--label` y `--esp-mib`. La
TUI usa `BOOTEABLE` y el tamaño automático: 64 MiB con sectores de 512 y 260 MiB
con sectores de 4096 (4Kn). Si el destino es pequeño, la ESP automática se
reduce al mayor tamaño que quepa sin bajar del mínimo FAT32.

El profesor permite librerías y APIs del sistema operativo, pero las operaciones
de detectar, particionar, formatear, escribir, sincronizar y verificar las hace
nuestro código. Por eso GPT y FAT32 se generan en `image/` y no se invocan
`parted`, `mkfs.*` ni `dd` como binarios externos.

## Ejecutar

```bash
sudo ./build/booteable   # TUI real; sin sudo enumera y exporta, pero no escribe
```

La TUI unificada muestra dos columnas: las USB detectadas y la fuente de la
imagen. La primera fila de la fuente es siempre **Imagen integrada BOOTEABLE**
(GPT + FAT32 + `BOOTX64.EFI` incrustado, arranque UEFI); debajo aparece el
navegador de carpetas e imágenes `.iso`/`.img`. `↑/↓` recorre la lista, `Enter`
entra en una carpeta, sube con `..` (o `Backspace`) o elige una imagen. Al
elegir una ISO se inspecciona sola y el modo se autodetecta: *Extraer ISO* para
ISO9660 y *Copiar en bruto* para imágenes GPT/MBR. La fila **Modo** permite
forzar el otro camino cuando la ISO también admite copia literal.

El resto del flujo es común: confirmación con casilla y `Enter`, pausa real
antes de abrir la USB (`[ Continuar y escribir ]`), progreso y resultado
verificado. Atajos: `F5` actualiza dispositivos y carpeta, `F8` exporta la
imagen integrada (`64 MiB` o geometría de la USB), `F9` pliega/despliega el
rail, `F10` sale; `Esc` cancela o vuelve según la pantalla. Sin privilegios se
puede explorar, inspeccionar y exportar, pero el botón de preparar queda
deshabilitado con el mensaje de privilegios.

La CLI headless construye y verifica imágenes sin tocar hardware:

```bash
# Construir una imagen de 64 MiB con el EFI final incrustado
./build/booteable-image build --output build/booteable.img --size-mb 64

# Releer estructura, CRC, FAT, árbol EFI/BOOT y SHA-256 del binario
./build/booteable-image verify --image build/booteable.img

# Imagen para un dispositivo 4Kn (sector lógico de 4096)
./build/booteable-image build --output build/booteable-4kn.img \
  --sector-size 4096 --esp-mib 260

# Cambiar la etiqueta visible en FAT32 y GPT
./build/booteable-image build --output build/lab.img --size-mb 80 \
  --label BOOTLAB

# Extraer una ISO a un medio UEFI/GPT con el BOOTX64.EFI visible
./build/booteable-image media --iso build/linux.iso \
  --output build/usb.img --size-mb 1024 \
  --scheme gpt --target uefi --fs fat32

# La misma ISO como medio BIOS/MBR con SYSLINUX instalado
./build/booteable-image media --iso build/linux.iso \
  --output build/usb-bios.img --size-mb 1024 \
  --scheme mbr --target bios --fs fat16
```

`media` inspecciona la ISO, arma el plan de arranque y solo entonces crea la
salida. Si la ISO no incluye un cargador para el destino elegido, o si la
combinación es inválida (BIOS + GPT), termina con un mensaje y **no escribe
nada**. El medio resultante se relee con `MediaVerifier` y, en BIOS, además se
comprueba la firma del MBR, la partición activa, el boot sector de SYSLINUX y el
puntero al primer sector de `ldlinux.sys`.

El mismo flujo se puede ejecutar sin USB con `prepare`, que inspecciona,
valida y planifica antes de crear el destino:

```bash
./build/booteable-image prepare --device build/usb.img \
  --image build/linux.iso --mode iso --scheme gpt \
  --boot uefi --fs fat32 --label BOOTLAB --size-mb 1024 --yes

./build/booteable-image prepare --device build/usb-bios.img \
  --image build/linux.iso --mode iso --scheme mbr \
  --boot bios --fs fat16 --size-mb 1024 --yes
```

`--size-mb` es el tamaño exacto del archivo. En una imagen de 64 MiB la ESP
automática de 64 MiB no entra junto a la GPT, así que se reduce al mayor tamaño
posible (unos 62 MiB, por encima del mínimo FAT32). Si se pide `--esp-mib`
explícito y no entra, el build falla.

Con la imagen verificada se puede preparar un destino. En una USB real hay que
ejecutar con `sudo`; sin `--yes` la CLI pide confirmación explícita antes de
abrir el dispositivo. Un archivo regular del tamaño exacto sirve como destino de
prueba y no requiere privilegios:

```bash
# Destino real (se requiere root y confirmación)
sudo ./build/booteable-image flash --device /dev/sdb \
  --image build/booteable.img

# Destino de prueba sin tocar hardware
truncate -s $((64 * 1024 * 1024)) build/usb.img
./build/booteable-image flash --device build/usb.img \
  --image build/booteable.img --yes
```

`flash` rechaza una imagen cuyo sector lógico o tamaño no coincide con el
destino, rechaza discos del sistema y dispositivos sin identidad estable, y
desmonta solo las particiones del destino antes de escribir. El resultado
informa la etapa, los bytes escritos y los hashes releídos; solo imprime
`VERIFICADO` cuando la relectura reproduce todas las regiones del manifiesto.

## Prueba virtual

El programa EFI se compila e incrusta en cada build. Para arrancarlo en QEMU con
OVMF sin tocar hardware:

```bash
./tools/run-qemu.sh --headless
```

El script detecta OVMF (`/usr/share/OVMF/OVMF_CODE_4M.fd`, `OVMF_CODE.fd` o las
variables `OVMF_CODE`/`OVMF_VARS`), arma una ESP temporal con `fat:rw:` y busca
el marcador `BOOTEABLE-BOOT-OK` en la consola serie. Después espera el apagado
limpio del equipo: el programa se apaga solo a los 10 s o al pulsar una tecla.
Si faltan QEMU u OVMF, sale con código 77 para que CTest lo salte.

También se puede arrancar desde la imagen GPT/FAT32 completa que construye el
preparador, incluida una imagen 4Kn:

```bash
./tools/run-qemu.sh --headless --image build/booteable.img
./tools/run-qemu.sh --headless --image build/booteable-4kn.img \
  --sector-size 4096
```

El mismo script arranca medios extraídos de una ISO, tanto por UEFI como por
SeaBIOS. En BIOS usa `--firmware bios` y busca el marcador del cargador BIOS; no
necesita OVMF:

```bash
./tools/test-qemu-boot-media.sh ./build/booteable-image python3 build \
  uefi gpt fat32
./tools/test-qemu-boot-media.sh ./build/booteable-image python3 build \
  bios mbr fat16
```

La salida esperada (`BOOTEABLE-BOOT-OK` en UEFI, `BOOTEABLE-BIOS-OK` en BIOS) y
los hashes de las imágenes de la última corrida están en
[`docs/p1/Evidencias.md`](docs/p1/Evidencias.md).

## Pruebas

```bash
ctest --test-dir build -j4 --output-on-failure

# Una suite concreta, sin pasar por CTest.
./build/booteable_tests flash
./build/booteable_tests prep_controller
```

Las pruebas son headless, no requieren red, root ni una USB real. La corrida
final de la parte 2 completó **46/46 en 323,58 s** en WSL con cuatro núcleos
(ver [`docs/p2/Evidencias.md`](docs/p2/Evidencias.md)); la parte 1 conserva sus
tiempos históricos en [`docs/p1/Evidencias.md`](docs/p1/Evidencias.md):

- `test_validation`, `test_fake_controller`, `test_core` (CRC32 y SHA-256),
  `test_layout`, `test_gpt`, `test_fat32` e `test_image_roundtrip`: dominio,
  geometría, GPT, FAT32 y corrupción de cada región.
- `test_safety_policy`, `test_sysfs_source`, `test_mount_manager` y
  `test_device_writer`: enumeración con fixtures, política, montajes y escritor.
- `test_flash`: escritura y relectura en archivo regular, desconexión simulada,
  cancelación, tamaños/sectores incompatibles y fallo de desmontaje.
- `test_prep_controller` y `test_ui_flow`: hilos, privilegios, exportación,
  cancelación, ausencia de descriptores colgados, escenas a 80×24 y 120×40.
- `efi_binary`: cabecera PE32+, subsistema EFI, ausencia de imports de Windows y
  presencia del marcador.
- `image_cli`: `build`/`verify` en 512 y 4096, tamaño exacto, etiqueta, detección
  de corrupción y control cruzado opcional con `fsck.vfat`.
- `flash_cli`: `flash` sobre un archivo regular del tamaño exacto, rechazo de
  tamaños distintos y de imágenes corruptas, y ninguna escritura sin
  confirmación. No requiere root ni USB.
- `qemu_boot` y `qemu_boot_image`: arranque real en OVMF, desde la carpeta y
  desde la imagen construida. Se saltan con código 77 si faltan QEMU u OVMF.
- `qemu_boot_4kn`: la misma imagen con sector lógico de 4096 y ESP de 260 MiB,
  presentada como disco virtio 4Kn.
- `qemu_secure_boot`: prueba negativa con OVMF Secure Boot; exige que el binario
  sin firma sea bloqueado. También se salta si faltan las imágenes de OVMF con
  Secure Boot.
- `test_boot_provisioner`: planificador UEFI y SYSLINUX, rechazo de BIOS + GPT y
  de una ISO sin cargador, construcción de un medio BIOS/FAT16 y verificación de
  MBR, VBR, mapa de sectores y checksum de `ldlinux.sys`.
- `media_cli`: el comando `media` rechaza una ISO sin cargador y BIOS + GPT sin
  crear el archivo, y extrae una ISO UEFI real.
- `raw_flasher` y `runner_media`: copia raw con SHA-256, limpieza de cola,
  cancelación y despacho de los tres modos con pausa antes de escribir.
- `prep_controller_p2`: controlador con runner inyectado, hilos, pausa y
  cancelación honesta.
- `prepare_cli`: matriz de extracción, raw, rechazos sin salida, corrupción del
  cargador y determinismo.
- `ui_flow_p2` y `ui_scene_p2`: flujo unificado con la imagen integrada como
  primera fuente, navegador de carpetas, autodetección ISO/raw, rail, exportación
  solo de la integrada, confirmación, progreso y layouts de 80×24 y 120×40.
- `ui_flow` y `ui_scene`: wizard histórico de la parte 1, conservado como
  regresión aunque ya no sea la entrada de la aplicación.
- `qemu_boot_media_uefi_gpt_fat32`, `qemu_boot_media_uefi_mbr_fat32`,
  `qemu_boot_media_bios_mbr_fat16` y `qemu_boot_media_bios_mbr_fat32`: extraen
  una ISO de prueba y arrancan el medio en OVMF o SeaBIOS comprobando el
  marcador del cargador.

Las pruebas QEMU comparten las variables de OVMF y el log serie, así que CTest
las serializa con `RESOURCE_LOCK` aunque se ejecute con `-j4`.

## Secure Boot

El binario EFI **no está firmado**. Con Secure Boot activo, el firmware del
equipo de prueba no lo ejecutará; la herramienta no desactiva ni modifica claves.
Para la prueba física se usa un equipo de laboratorio con autorización y Secure
Boot desactivado. La firma con clave propia y `MOK` queda como trabajo futuro.

La prueba negativa se puede repetir a mano:

```bash
./tools/run-qemu.sh --headless --secure-boot
# QEMU/OVMF con Secure Boot: el binario sin firma fue bloqueado.
```

## Diagrama

Páginas:

1. **Componentes**: los módulos agrupados por mundo, el medio USB como puente y
   la cadena firmware → servicios UEFI → programa propio.
2. **Clases**: enums, structs del dominio, contratos e implementaciones de
   WP3/WP4 (`PrepController`, `PrepRunner`, `DeviceFlasher`), con compartimentos
   y relaciones UML nativas.
3. **Secuencia**: enumerar, validar, confirmar, construir, escribir, sincronizar,
   verificar y cancelar, pasando por `PrepRunner` y `DeviceFlasher`.
4. **Estados**: la máquina `PrepStage` y los terminales de error y cancelación.
5. **Leyenda**: relaciones UML, visibilidad y estereotipos.

Las vistas previas están en [`docs/diagramas/`](docs/diagramas/README.md) y se
regeneran con `python3 tools/generate_diagram.py` y el CLI de draw.io.

## Estructura

```text
boot/         Aplicación EFI propia (freestanding, sin libc)
src/
  domain/     Tipos, enums y validación pura (congelado en WP0)
  core/       SHA-256, CRC32 y utilidades de bytes
  image/      ImageLayout, GPT, FAT32, ensamblado y verificador de imagen
  fs/         Árbol de archivos, FAT16/FAT32 y verificador de volumen
  partition/  Geometría, MBR y GPT
  boot/       Plan y parches de arranque (UEFI y SYSLINUX)
  device/     Enumeración sysfs, política, montajes, escritor y flujo de flash
  app/        FakePrepController, PrepController y PrepRunner
  ui/         Escenas, confirmación, progreso, resultado y formato
  cli/        build, verify, inspect, media y flash
assets/       Binarios de referencia de SYSLINUX y su licencia
tools/        build-efi, embed-efi, embed-bootloaders, make-boot-iso, run-qemu,
              check-efi, test-image-cli, test-media-cli, test-qemu-boot-media
tests/        Pruebas headless con CTest
docs/         Índice, glosario compartido y diagrama
docs/p1/      Documentación de la primera parte
docs/p2/      Documentación de la segunda parte (imágenes, ISO, FS y arranque)
```

## Seguridad

- La herramienta solo acepta dispositivos **extraíbles por USB** con identidad
  verificable (serie y `by-id`) y rechaza el disco que contiene `/` o `/boot`.
- Vuelve a comprobar la identidad del dispositivo inmediatamente antes de abrir y
  después de cerrar; si cambió, falla sin declarar éxito.
- Exige marcar una casilla y pulsar `Enter`, y advierte que se perderá todo el
  contenido. Desmonta las particiones montadas antes de escribir.
- WP2 construye la imagen y WP3b la escribe sobre el dispositivo: `fsync`,
  `BLKFLSBUF`, relectura de las regiones del manifiesto y comparación de
  SHA-256. Una operación cancelada o interrumpida queda marcada como
  **incompleta** y nunca se informa como verificada.
- El programa de arranque no escribe en discos: solo usa consola/serie, espera
  una tecla con límite y se apaga con `ResetSystem`.
- Secure Boot bloquea binarios sin firma. La herramienta **no** desactiva ni
  altera claves: si el equipo lo tiene activo, se documenta el requisito y se
  prueba en un equipo de laboratorio con autorización.
