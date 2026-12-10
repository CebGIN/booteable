# Arranque BIOS con SYSLINUX

## 1. Motivo

La extracción de una ISO a un volumen FAT no puede reutilizar el cargador
`isolinux` de la ISO sin instalarlo: `isolinux.bin` está pensado para arrancar
desde CD y no busca archivos en una partición FAT del disco. Para BIOS se usa
SYSLINUX, que sí soporta FAT16/FAT32 y puede cargar kernel/initrd desde el medio.

No se invoca el comando `syslinux` en runtime. Sus binarios se incorporan al
ejecutable en tiempo de compilación y la instalación la implementa el proyecto.

## 2. Origen de los binarios

Los binarios de referencia viajan en el repositorio, en `assets/syslinux/`:

```text
assets/syslinux/mbr.bin              código de arranque del MBR (440 B)
assets/syslinux/ldlinux.vbr.bin      sector de arranque del volumen (512 B)
assets/syslinux/ldlinux.sys.template plantilla reubicable de ldlinux.sys
assets/syslinux/ldlinux.c32          módulo de SYSLINUX
assets/syslinux/memdisk              módulo para imágenes de disco
assets/syslinux/COPYING              licencia GPL-2.0 del paquete
```

El build **no busca** SYSLINUX en el sistema ni ejecuta el comando `syslinux`:
`tools/embed-bootloaders.py` lee esos archivos y genera
`build/generated/EmbeddedSyslinux.{hpp,cpp}` con un arreglo, el tamaño y el
SHA-256 de cada uno. `assets/syslinux/README.md` registra la versión y los
hashes de procedencia.

El destino debe usar MBR y sector lógico de 512 B. Si falta algún binario, la
compilación falla: la extracción BIOS forma parte de la entrega y no se degrada
en silencio.

## 3. Instalación

`plan_syslinux_boot` produce un `BootPlan`; `build_media_image` lo aplica cuando
el volumen ya está planificado:

1. Verificar MBR, destino BIOS y sector de 512 B. Si es GPT, rechazar.
2. Localizar `isolinux.cfg` (o `syslinux.cfg`) y copiarlo como `syslinux.cfg`,
   quitando los prefijos `/isolinux/`, `isolinux/`, `/syslinux/` y `syslinux/`.
3. Copiar los módulos del directorio de arranque de la ISO, más `ldlinux.c32` y
   `memdisk` embebidos cuando falten.
4. Agregar `ldlinux.sys` desde la plantilla, en memoria.
5. Planificar la FAT y obtener el primer sector de `ldlinux.sys`; se escribe en
   clústeres contiguos.
6. Reubicar la plantilla: mapa de extensiones contiguas, los dos sectores ADV y
   el checksum que SYSLINUX comprueba al arrancar.
7. Escribir el volumen y luego fusionar `ldlinux.vbr.bin` sobre el BPB: salto
   `EB 58 90`, OEM `SYSLINUX`, código desde `0x5A`, punteros al primer sector y
   `0x55AA`. Se conserva el BPB que escribió `FatBuilder`.
8. Escribir el MBR con `mbr.bin` y la partición activa.
9. Releer y verificar (sección 7).

No se copia el boot sector de la ISO porque su geometría y su sistema de
archivos no coinciden con el medio nuevo.

## 4. Configuración

La ISO puede traer:

- `isolinux/isolinux.cfg`;
- `boot/isolinux/isolinux.cfg`;
- `syslinux/syslinux.cfg`;
- `syslinux.cfg`;
- módulos `.c32`, `memdisk` y kernels/initrd en el mismo árbol.

Se copia la configuración como `syslinux.cfg` en el raíz y se conservan los
módulos y las rutas de kernel/initrd. Los prefijos de directorio de arranque se
eliminan porque en el medio los módulos quedan en la raíz.

## 5. Límites

- Solo MBR, destino BIOS y sectores de 512 B.
- Solo FAT16/FAT32.
- No exFAT.
- No GPT.
- No Windows.
- No ISOs sin configuración de arranque BIOS visible.

## 6. Verificación

Después de escribir, `verify_syslinux_install` relee la imagen y exige:

1. MBR con `0x55AA`, el código de `mbr.bin` y la partición activa con tipo
   distinto de cero.
2. Boot sector con salto `EB 58 90`, OEM `SYSLINUX`, `0x55AA` y el código de
   `ldlinux.vbr.bin` intacto salvo los punteros al primer sector.
3. Punteros del boot sector iguales al primer sector real de `ldlinux.sys`.
4. `ldlinux.sys`, `syslinux.cfg`, módulos y archivos copiados con su SHA-256 en
   el manifiesto del medio.

Además, la suite `boot_provisioner` comprueba el mapa de extensiones, los
sectores ADV y que el checksum de `ldlinux.sys` sume `0x3EB202FE`.

## 7. Pruebas

- `test_boot_provisioner`: plan BIOS, medio FAT16 real, parches y rechazos.
- `media_cli`: rechazo de una ISO sin cargador y de BIOS + GPT sin escribir.
- `qemu_boot_media_bios_mbr_fat16` y `qemu_boot_media_bios_mbr_fat32`: extraen
  una ISO y arrancan con SeaBIOS buscando `BOOTEABLE-BIOS-OK` en serie.
- Prueba manual con Debian netinst o Alpine en un equipo BIOS/CSM autorizado.

## 8. Riesgos

| Riesgo | Mitigación |
|---|---|
| Los binarios incrustados no coinciden con el formato esperado | `embed-bootloaders.py` fija SHA-256 y la suite valida firmas, offsets y checksum |
| Parcheo incorrecto del boot sector | Verificación estructural de la relectura más arranque real en QEMU |
| Configuraciones con rutas absolutas | Se conservan las rutas y se quitan solo los prefijos del directorio de arranque |
| Firmware BIOS antiguo | Probar en el equipo de laboratorio; documentar el resultado |
| BIOS + GPT | Rechazado explícitamente |
