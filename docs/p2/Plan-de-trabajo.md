# Plan de trabajo · Parte 2

Alcance acortado según la asignación: **FAT32 + FAT16**, sin exFAT ni perfil
Windows específico. Se mantienen los dos modos, MBR/GPT, BIOS/UEFI, las opciones
de formato, la validación, la confirmación, el progreso, la cancelación, la
sincronización y la verificación.

## 1. Equipo y responsabilidades

| Rol | Frente | Archivos |
|---|---|---|
| **Lead / integración** | Contratos, `app/`, CLI mínimo, CMake, revisión y documentos | `src/domain/`, `src/app/`, `src/cli/`, `CMakeLists.txt`, `docs/` |
| **Imágenes** | Inspección, ISO9660/Joliet/Rock Ridge `NM`, El Torito y detección UDF | `src/iso/`, `src/image/ImageProbe.*` |
| **Sistemas de archivos** | FAT16/FAT32, capacidad y verificación | `src/fs/` |
| **Particiones y medio** | MBR/GPT, una partición, alineación y constructor del medio | `src/partition/`, `src/image/MediaImageBuilder.*` |
| **Arranque** | UEFI, SYSLINUX para BIOS e incrustación de binarios | `src/boot/`, `tools/embed-bootloaders.py` |
| **Dispositivos** | Enumeración, política, montajes, raw y escritura | `src/device/` |
| **UI** | Selección, confirmación, progreso y resultado | `src/ui/`, `assets/ui/` |
| **Pruebas** | Fixtures, suites, QEMU y evidencias | `tests/`, `tools/` |

Reglas:

- El Lead integra primero los cambios de contrato.
- Cada WP tiene dueño y revisor distinto.
- Nadie mergea su propio cambio.
- No se toca una USB física hasta que las suites headless y QEMU estén verdes.
- Los cambios de seguridad se revisan contra `SafetyPolicy` y `MountManager`.
- No hay fechas en este documento; el cronograma se maneja fuera del repositorio.

## 2. Hitos

| Hito | Contenido | Resultado |
|---|---|---|
| **H1** | WP8 + WP9 | `inspect` reconoce ISO, GPT/MBR híbrida y soporte BIOS/UEFI |
| **H2** | WP10 + WP11 + WP12 UEFI + WP13 + WP14 + WP15 | ISO Linux extraída a UEFI, verificada y arrancando en OVMF |
| **H3** | WP12 SYSLINUX + FAT16 + WP15 | ISO Linux extraída a BIOS, verificada y arrancando en SeaBIOS |
| **H4** | WP15 completo | Suites, fixtures, CLI mínimo y matriz de pruebas en verde |
| **H5** | WP16 | Documentación, evidencias, prueba física y tag `entrega-p2` | Entrega documentada y marcada; prueba física pendiente de laboratorio |

## 3. Paquetes de trabajo

### WP8 · Contratos y modelo P2

**Depende de:** tag `entrega-p1`.
**Objetivo:** fijar tipos y validación antes de implementar.

Entregables:

- enums `PrepMode`, `FirmwareTarget`, `PartitionScheme`;
- `FileSystemKind { Fat16, Fat32 }`;
- `ImageKind` (`Iso9660`, `IsoHybrid`, `RawGpt`, `RawMbr`, `Udf`, `Unknown`);
- `FormatOptions`, `ImageInfo`, `MediaPlan`, `CapacityEstimate`;
- `validate_media_config`, `capabilities`, `estimate`;
- extensión aditiva de `IPrepController` e `IPrepRunner`;
- fixtures de validación de la matriz;
- adaptación de `FakePrepController` para la UI.

Criterio de salida:

- P1 compila y pasa sin cambios de comportamiento.
- La matriz de compatibilidad se prueba con fixtures, sin hardware.
- Los mensajes de rechazo son estables y están en español.

### WP9 · Inspección de imágenes e ISO básica

**Depende de:** WP8.
**Objetivo:** saber qué imagen se eligió y qué puede hacer.

Entregables:

- `ImageProbe` para ISO, GPT, MBR, híbrida y firma UDF;
- `Iso9660` con PVD, Joliet y Rock Ridge `NM`;
- `ElTorito` con entradas BIOS/UEFI;
- detección de `EFI/BOOT/BOOTX64.EFI` en el árbol ISO;
- CLI `inspect`.

Recortes respecto del plan anterior:

- sin multi-extent, `CE`, `SL`, `PX` ni `TF`;
- sin parser UDF; solo se detecta la firma para advertir en raw;
- sin parser de imágenes FAT de El Torito: se exige el cargador visible en el
  árbol ISO;
- sin perfil Windows.

Criterio de salida:

- Detecta una ISO Linux y una imagen raw.
- Lista archivos, cargadores y límites.
- Rechaza rutas inválidas, ciclos y duplicados.
- No modifica la imagen.

### WP10 · FAT16 y FAT32

**Depende de:** WP8.
**Objetivo:** formatear y poblar volúmenes FAT reales.

Entregables:

- `FileTree` y resolución de nombres;
- `FatBuilder` con FAT16/FAT32, LFN, clúster configurable y rápido/completo;
- cálculo de capacidad y límite 4 GiB − 1;
- `FsVerifier` para FAT;
- pruebas de LFN, directorios, clústeres y corrupción.

Criterio de salida:

- `fsck.vfat -n` opcional no reporta errores en las fixtures.
- Un archivo de 4 GiB − 1 entra; uno mayor se rechaza.
- FAT16 se deshabilita si el volumen no entra.
- El formato completo informa progreso y cancela.

### WP11 · Particiones y constructor del medio

**Depende de:** WP8 + WP10.
**Estado:** implementado. La construcción del volumen usa el `FatBuilder` de
WP10; no queda una segunda implementación de FAT en el árbol.
**Objetivo:** construir una imagen extraída completa con una sola partición.

Entregables:

- `PartitionLayout` con alineación de 1 MiB;
- `MbrWriter` clásico;
- `GptWriter` con ESP única;
- `MediaImageBuilder` con partición, FS, archivos y GPT de respaldo;
- `MediaVerifier` estructural;
- pruebas de MBR/GPT, solapamientos y corrupción.

Combinaciones:

- GPT + UEFI.
- MBR + UEFI.
- MBR + BIOS.
- GPT + BIOS se rechaza.

Criterio de salida:

- La imagen construida se verifica releyéndola.
- Un byte alterado en MBR, GPT, FAT o archivo hace fallar la verificación.
- La GPT de respaldo queda en el último LBA.
- BIOS + GPT se rechaza.

Implementación:

- `src/partition/PartitionLayout.{hpp,cpp}` calcula la geometría alineada a
  1 MiB y rechaza BIOS + GPT y GPT con FAT16.
- `src/partition/MbrWriter.{hpp,cpp}` escribe el MBR clásico con la partición
  activa; `src/partition/GptWriter.{hpp,cpp}` arma el MBR protector, la GPT
  primaria y la GPT de respaldo.
- `src/fs/FatBuilder.{hpp,cpp}` y `src/fs/FatLayout.{hpp,cpp}` son los de WP10;
  WP11 los usa para escribir el volumen FAT16/FAT32 dentro de la partición.
- `src/image/MediaImageBuilder.{hpp,cpp}` construye el archivo disperso,
  sincroniza, cierra y lo relee.
- `src/image/MediaVerifier.{hpp,cpp}` valida MBR/GPT, BPB, FAT, árbol de
  directorios, archivos y manifiesto.
- Suites: `partition_layout` y `media_builder`.

### WP12 · Arranque

**Depende de:** WP10 + WP11.
**Estado:** implementado. SYSLINUX viaja incrustado en el binario; en tiempo de
ejecución no se invoca la herramienta `syslinux`.
**Objetivo:** copiar o instalar el cargador correcto.

Entregables:

- `BootProvisioner` y `UefiBoot`;
- `SyslinuxBoot` e incrustación de SYSLINUX;
- verificación de cargadores;
- QEMU UEFI y BIOS.

Criterio de salida:

- UEFI arranca desde GPT y MBR.
- BIOS arranca desde MBR con FAT16 y FAT32.
- BIOS + GPT se rechaza.
- La ISO sin cargador se rechaza antes de escribir.

Implementación:

- `src/boot/BootPlan.hpp` define el plan (`BootFile`, `BootPatch`, `BootPlan`)
  que comparten UEFI y BIOS; el contenido de un archivo puede viajar en memoria
  o leerse de la ISO en un offset concreto.
- `src/boot/UefiBoot.{hpp,cpp}` elige `EFI/BOOT/BOOTX64.EFI`, comprueba la firma
  `MZ` y copia el árbol `EFI/` con la ruta canónica.
- `src/boot/SyslinuxBoot.{hpp,cpp}` arma el medio BIOS: adapta `isolinux.cfg` a
  `syslinux.cfg`, copia los módulos, reubica `ldlinux.sys`, parchea el mapa de
  sectores y los ADV, y fusiona `ldlinux.bss` sobre el BPB del volumen.
- `assets/syslinux/` guarda los binarios de referencia (`mbr.bin`,
  `ldlinux.vbr.bin`, `ldlinux.sys.template`, `ldlinux.c32`, `memdisk`) con su
  `COPYING`; `tools/embed-bootloaders.py` los convierte en `EmbeddedSyslinux.*`
  y fija sus SHA-256 en la compilación.
- `src/image/MediaImageBuilder.{hpp,cpp}` aplica el plan: escribe MBR con el
  código de SYSLINUX, fusiona el VBR después de la FAT y verifica la relectura
  con `verify_syslinux_install` (firma del MBR, partición activa, firma y
  puntero al primer sector de `ldlinux.sys`).
- CLI `media`: extrae una ISO al medio, elige UEFI/BIOS, GPT/MBR y FAT16/FAT32,
  y rechaza sin crear la salida cuando no hay cargador o la combinación es
  inválida.
- Suites: `boot_provisioner` (planificador, parches y verificaciones), más
  `media_cli` y `qemu_boot_media_*` para los arranques reales.

### WP13 · Runner, raw y controlador

**Depende de:** WP9 + WP10 + WP11 + WP12.
**Estado:** implementado. `PrepRunner::run_media` despacha los tres modos sobre
el mismo hilo y la misma pausa que P1; `RawImageFlasher` copia y verifica por
SHA-256; `MediaPlanner` valida y arma el plan de extracción.
**Objetivo:** unificar los modos y la escritura raw.

Entregables:

- despacho `Builtin`/`Raw`/`IsoExtract`;
- `RawImageFlasher` con copia por bloques, sync y SHA-256;
- etapas nuevas y mapeo de progreso;
- planificación y pausa antes de escribir;
- hilo y cancelación;
- errores de dominio.

Criterio de salida:

- UI y CLI mínimo usan el mismo flujo.
- No se abre el dispositivo si la validación falla.
- La pausa antes de escribir no toca la USB.
- La cancelación deja `Incomplete`.
- No quedan descriptores abiertos.

Implementación:

- `src/device/RawImageFlasher.{hpp,cpp}` copia la imagen en bloques de 1 MiB,
  sincroniza, relee y compara SHA-256. Si el destino es mayor y la imagen es
  ISO/híbrida limpia la cola; con GPT exige tamaño exacto. El escritor se
  inyecta para probar con archivos regulares y fallos simulados.
- `src/app/MediaPlanner.{hpp,cpp}` valida la matriz, estima capacidad y
  comprueba el cargador antes de abrir el dispositivo.
- `PrepRunner::run_media` despacha `Builtin` → `run`, `Raw` →
  `RawImageFlasher` e `IsoExtract` → `MediaImageBuilder` +
  `MediaImageFlasher` (verificación por hash de regiones, porque
  `ImageVerifier` es específico de la imagen P1).
  Las etapas nuevas de `PrepStage` se agregaron al final del enum y el
  mapeo de progreso vive en el runner.
- `PrepController` implementa `inspect_image`, `image_candidates` y
  `start_media` reutilizando hilo, mutex, cancelación y pausa de `start`.
- Suites: `raw_flasher` y `runner_media`.

### WP14 · UI simple

**Depende de:** WP13.
**Estado:** implementado. La UI consume `start_media` de WP13 y los contratos de
WP8; el flujo real ya no depende de un runner simulado.
**Objetivo:** recorrer el flujo sin lógica de negocio.

Pantallas:

1. **Selección**: dispositivo, ruta de imagen, modo, esquema, destino, FS,
   etiqueta, clúster y rápido/completo.
2. **Confirmación**: resumen, capacidad, advertencia y casilla.
3. **Progreso/Resultado**: etapas, avance, cancelación y resultado.

Entregables:

- escena de selección con filas de opción y `LineEdit` para la ruta;
- confirmación ampliada;
- progreso y resultado;
- `ui_flow_p2` y `ui_scene_p2` a 80×24 y 120×40.

Recortes originales de WP14 (el integrado y el navegador se agregaron después):

- ~~sin navegador de archivos~~;
- sin wizard de seis pasos;
- ~~sin modo Integrado P1 en la UI nueva~~; se agregó como fuente del flujo
  único y se conserva además por CLI/pruebas.

Criterio de salida:

- Las opciones se actualizan al cambiar imagen, dispositivo o modo.
- Las combinaciones inválidas se ven deshabilitadas con motivo.
- No se puede preparar sin confirmación.
- La UI sigue operativa durante el trabajo.

Implementación:

- `src/ui/MediaApp.{hpp,cpp}` coordina las tres pantallas y no incluye lógica de
  dominio: pide `inspect_image`, `capabilities`, `validate_media`, `estimate` y
  `start_media` a `IPrepController`.
- `src/ui/MediaSelectionScene`, `MediaConfirmScene` y `MediaProgressScene`
  resuelven y refrescan los widgets de sus escenas declarativas.
- `assets/ui/booteable_media_*.gscene` define la selección con navegador y
  `LineEdit` para ruta y etiqueta, la confirmación ampliada y la pantalla de
  progreso/resultado. El shell con rail se comparte con la parte 1.
- La entrada `./build/booteable` abre la UI unificada y usa el runner real de
  WP13 para los tres modos. La imagen integrada es la primera fuente; `F8`
  exporta solo esa imagen.
- Suites: `ui_flow_p2` y `ui_scene_p2`, con layouts de 80×24 y 120×40, fuente
  integrada, navegación de carpetas, autodetección y rail.

### WP15 · Pruebas, fixtures y CLI mínimo

**Depende de:** WP13.
**Estado:** implementado. `prepare` ejerce los tres modos sobre un archivo
regular; `prep_controller_p2` y `prepare_cli` cubren el flujo completo sin root.
**Objetivo:** demostrar todo sin root ni USB.

Entregables:

- CLI `inspect` y `prepare` para pruebas;
- `tools/make-test-iso.py`;
- `tools/run-qemu.sh --firmware bios|uefi`;
- suites nuevas y registro en CTest;
- pruebas de matriz y corrupción.

Criterio de salida:

- `ctest` pasa sin red, root ni USB.
- QEMU se salta con código 77 si falta firmware.
- Las suites QEMU se serializan con `RESOURCE_LOCK`.
- Las fixtures son deterministas.

Implementación:

- `src/cli/main.cpp` agrega `prepare`: inspecciona, valida con `MediaPlanner`
  y ejecuta `PrepRunner::run_media`. El destino ausente se crea como archivo
  disperso solo después de validar; sin `--yes` no se crea ni se escribe.
- `tests/test_prep_controller_p2.cpp` comprueba el controlador real con un
  runner inyectado: despacho, pausa, cancelación e inspección.
- `tools/test-prepare-cli.sh` y CTest `prepare_cli` comprueban la matriz, raw,
  rechazos, corrupción del cargador y determinismo sin USB ni root.
- `make-test-iso.py` y `run-qemu.sh --firmware` ya cubrían sus entregables y
  se reutilizan sin cambios.

### WP16 · Integración y entrega

**Depende de:** WP14 + WP15.
**Estado:** implementado. Documentación y evidencias cerradas con el tag
anotado `entrega-p2`. La prueba física queda registrada como pendiente de
laboratorio; el diagrama P2 se difiere según la prioridad de recorte 3.
**Objetivo:** cerrar la parte 2.

Entregables:

- documentación final;
- diagrama actualizado si el tiempo lo permite;
- evidencias de build/CTest/QEMU;
- prueba física P2;
- guion de demo;
- tag `entrega-p2`.

Criterio de salida:

- `ctest` verde.
- Arranque UEFI y BIOS documentado.
- No quedan procesos, montajes ni descriptores colgados.
- P2 queda registrada en `Evidencias.md`.

Implementación:

- Se integró la rama de WP15 en `main` y se resolvieron los conflictos de
  documentación; `prepare` y `prep_controller_p2` pasan a formar parte del
  mismo árbol que la UI de WP14.
- Se alineó la detección BIOS de `ImageProbe` con el SYSLINUX incrustado de
  WP12: una ISO con `isolinux.cfg`/`syslinux.cfg` visible ya no se rechaza en
  `prepare`, y la validación y `capabilities` ven el mismo soporte.
- `UiFormat` cubre las seis etapas nuevas de WP13, antes ausentes en el
  formateador de la UI; la compilación queda sin avisos del compilador. La
  suite `ui_flow_p2` comprueba las etiquetas, su orden de progreso y el mapeo
  de cada etapa al wizard.
- `Evidencias.md` registra el build, la corrida 46/46 en WSL, los hashes de la
  fixture y de los cuatro medios, los cinco arranques UEFI y los dos BIOS, la
  comprobación de limpieza y el estado pendiente de la prueba física.
- `Prueba-fisica.md` conserva el checklist completo y `Guion-demo.md` añade la
  reproducción headless. `README.md` y `docs/p2/README.md` reflejan el cierre.

## 4. Dependencias

```text
entrega-p1
  └─ WP8
      ├─ WP9
      ├─ WP10
      ├─ WP11
      └─ WP12
           └─ WP13
               ├─ WP14
               └─ WP15
                   └─ WP16
```

Ruta crítica:

```text
WP8 → WP10 → WP11 → WP12 → WP13 → WP14 → WP16
```

WP9 y WP13 pueden avanzar en paralelo con WP10/WP11/WP12. WP15 puede empezar
cuando WP13 tenga el flujo mínimo.

## 5. Prioridad de recorte

Si el tiempo aprieta:

1. UEFI + MBR: se puede rechazar y dejar solo UEFI + GPT.
2. QEMU BIOS: queda prueba manual documentada.
3. Diagrama P2: se actualiza después de la entrega.
4. Prueba física con dos ISOs: queda una sola ISO.

**No se recorta:** destino seguro, confirmación, capacidad, límites de archivo,
desmontaje, sync, verificación, cancelación honesta, validación de
combinaciones y arranque UEFI/BIOS.

## 6. Fuera de alcance

- exFAT.
- Windows como perfil específico (raw genérico sigue disponible).
- UDF como origen extraíble.
- Split WIM, NTFS y drivers UEFI.
- BIOS + GPT.
- Multi-extensión de ISO9660 y atributos POSIX.
- CLI completa, navegador de archivos y wizard de seis pasos.
- Secure Boot, firma y MOK.

## 7. Riesgos

| Riesgo | Impacto | Mitigación |
|---|---|---|
| SYSLINUX ausente en build | Sin BIOS | CMake lo detecta; documentar instalación |
| Parcheo de boot sector | Medio no arranca | Pruebas con fixture y QEMU |
| ISO con nombres inválidos | Copia incorrecta | Rechazo con lista de rutas |
| BIOS + GPT | No soportado | Rechazo explícito |
| Pruebas QEMU lentas | Presupuesto de CTest | Serializar y separar suites opcionales |
| USB física escasa | Prueba P2 limitada | Turnos y respaldo; nunca usar el disco del sistema |
