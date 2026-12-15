# Parte 2 · Preparador de medios USB booteables

Estado: **WP8–WP16 entregados** (tag `entrega-p2`). Prueba física pendiente de laboratorio.
Alcance: **FAT32 + FAT16**, sin exFAT ni perfil Windows específico.

Este directorio contiene la documentación de la segunda parte de la asignatura.
La parte 1 quedó cerrada con el tag anotado **`entrega-p1`** y conserva su
documentación en `docs/p1/`. La parte 2 se desarrolla sobre una rama de trabajo
sin reescribir ese estado.

## Relación con la parte 1

La parte 1 entrega un preparador UEFI que construye una imagen GPT/FAT32 con un
programa de arranque propio (`BOOTX64.EFI`). La parte 2 conserva ese camino como
modo **Integrado P1** y agrega:

- escritura de imágenes completas en bruto;
- extracción de archivos desde ISOs Linux;
- elección real de MBR/GPT, BIOS/UEFI y FAT16/FAT32;
- copia, sincronización y verificación de archivos;
- UI y CLI mínima para seleccionar imagen, modo y opciones.

El modo Integrado P1 no es un requisito nuevo: existe para no romper la entrega
anterior y para que las pruebas de regresión sigan cubriendo el programa de
arranque propio.

La entrada de la aplicación es una única TUI (`./build/booteable`): selector de
destino, navegador de fuentes con la **imagen integrada BOOTEABLE** como primera
opción, opciones dinámicas, confirmación y progreso/resultado. Las ISOs se
autodetectan y se extraen; las imágenes completas se copian en bruto. El rail de
la parte 1 sigue disponible (`F5`, `F8`, `F9`, `F10`) y la exportación `F8`
aplica solo a la imagen integrada. El runner real de WP13 atiende `start_media`
también para `Builtin`. El wizard de tarjetas de la parte 1 se conserva
compilado y con sus suites como regresión, pero ya no es la entrada. Las suites
`ui_flow_p2` y `ui_scene_p2` ejercitan el flujo unificado con
`FakePrepController` y layouts de 80×24 y 120×40.

## Recortes de alcance

Quedan fuera de esta entrega:

- exFAT;
- Windows como perfil específico;
- UDF como origen extraíble;
- split WIM, NTFS y drivers UEFI;
- BIOS + GPT;
- CLI completa y wizard de seis pasos como interfaz principal.

Raw sigue siendo genérico: puede copiar una ISO Windows u otra imagen no
reconocida, pero no la inspecciona ni configura su arranque.

## Índice

| Documento | Contenido |
|---|---|
| [`Requerimientos.md`](Requerimientos.md) | Requerimientos RF-P2, restricciones, perfiles y pruebas de aceptación |
| [`Arquitectura.md`](Arquitectura.md) | ADRs, módulos, contratos, flujo, verificación y UI |
| [`Matriz-compatibilidad.md`](Matriz-compatibilidad.md) | Combinaciones válidas de modo, esquema, arranque, FS e imagen |
| [`Perfiles-ISO.md`](Perfiles-ISO.md) | Detección y extracción de ISOs Linux |
| [`Syslinux.md`](Syslinux.md) | SYSLINUX embebido para arranque BIOS |
| [`Plan-de-trabajo.md`](Plan-de-trabajo.md) | Paquetes WP8–WP16, dependencias y criterios de salida |
| [`Pruebas.md`](Pruebas.md) | Suites, fixtures, QEMU y pruebas manuales |
| [`Prueba-fisica.md`](Prueba-fisica.md) | Checklist de la prueba física P2 |
| [`Evidencias.md`](Evidencias.md) | Registro de build, CTest, QEMU y pruebas físicas |
| [`Guion-demo.md`](Guion-demo.md) | Guion de la demostración de la parte 2 |

## Convenciones

- Los requerimientos nuevos usan el prefijo **RF-P2**.
- Los paquetes de trabajo continúan la numeración de la parte 1: **WP8–WP16**.
- Las pruebas nuevas se identifican como **P2-xx**.
- “Soportado” significa implementado y cubierto por una prueba. “Rechazado” es
  una validación explícita con motivo, no un fallo silencioso.
- Todo lo marcado como *trabajo futuro* no forma parte de la entrega.
- El código y los identificadores van en inglés; la prosa y la UI, en español.

## Estado de implementación

| Área | Estado |
|---|---|
| Contratos de dominio P2 | Implementado (WP8) |
| Inspección de imágenes e ISO9660 | Implementado (WP9) |
| FAT16/FAT32 | Implementado (WP10) |
| MBR/GPT y constructor del medio | Implementado (WP11) |
| Arranque UEFI y SYSLINUX BIOS | Implementado (WP12) |
| Runner, raw y controlador | Implementado (WP13) |
| UI unificada con navegador de fuentes | Implementado (WP14 + integración) |
| Pruebas, fixtures y CLI mínimo | Implementado (WP15) |
| Integración y entrega | Entregado (WP16) |

WP11 agrega `PartitionLayout`, `MbrWriter`, `GptWriter`, `MediaImageBuilder` y
`MediaVerifier` para construir y releer una imagen extraída completa. La
construcción del volumen usa el `FatBuilder`/`FatLayout` de WP10; no hay una
segunda implementación de FAT en el árbol integrado. WP12 agrega `src/boot/`:
`BootProvisioner` elige UEFI o BIOS, `UefiBoot` copia `EFI/BOOT/BOOTX64.EFI` y
`SyslinuxBoot` instala SYSLINUX en MBR, boot sector y `ldlinux.sys` usando los
binarios de `assets/syslinux/`, incrustados en la compilación.

WP13 agrega `src/device/RawImageFlasher.{hpp,cpp}` para la copia raw por
bloques con SHA-256 y limpieza de cola, `src/device/MediaImageFlasher.{hpp,cpp}`
para escribir y verificar el medio extraído por hash de regiones (el
`ImageVerifier` de P1 no acepta los nombres largos de WP10),
`src/app/MediaPlanner.{hpp,cpp}` para validar y planificar la extracción, y la
implementación real de
`IPrepRunner::run_media` e `IPrepController::start_media`. Los tres modos
comparten el hilo, la pausa antes de escribir y la cancelación honesta del modo
integrado. Las suites `raw_flasher` y `runner_media` cubren los tres despachos
sin USB ni root.

WP15 agrega el comando `prepare` de la CLI: inspecciona, valida y planifica
antes de escribir un archivo regular de destino, sin root ni USB. Las suites
`prep_controller_p2` y `prepare_cli` cubren hilos, pausa, cancelación, la matriz
de combinaciones, los rechazos, la corrupción del cargador y el determinismo.
`make-test-iso.py` y `run-qemu.sh --firmware` ya cubrían sus entregables y se
reutilizan sin cambios.

WP16 integra WP15 en `main`, alinea la detección BIOS con el SYSLINUX incrustado,
cubre las etiquetas de las seis etapas P2 en `ui_flow_p2` y documenta la entrega:
`Evidencias.md` registra el build, las 46 suites en verde, los hashes de los
medios y los arranques UEFI/BIOS; `Prueba-fisica.md`
conserva el checklist para el laboratorio y `Guion-demo.md` incluye la
reproducción headless. La prueba física no se ejecutó en este entorno y se
reporta como pendiente. El diagrama P2 queda diferido por la prioridad de
recorte 3 del plan.

La documentación se escribió antes de implementar para fijar el alcance y evitar
que la UI o las pruebas inventen reglas que el dominio no valida.

WP10 vive en `src/fs/`: `FileTree` normaliza rutas y nombres 8.3/LFN,
`FatLayout` calcula y planifica la geometría, `FatBuilder` escribe BPB, FAT,
directorios y datos, y `FsVerifier` relee el volumen. Las pruebas no dependen de
ISOs ni de hardware: usan archivos temporales y `fsck.vfat` es opcional.
