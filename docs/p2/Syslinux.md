# Arranque BIOS con SYSLINUX

## 1. Motivo

La extracción de una ISO a un volumen FAT no puede reutilizar el cargador
`isolinux` de la ISO sin instalarlo: `isolinux.bin` está pensado para arrancar
desde CD y no busca archivos en una partición FAT del disco. Para BIOS se usa
SYSLINUX, que sí soporta FAT16/FAT32 y puede cargar kernel/initrd desde el medio.

No se invoca el comando `syslinux` en runtime. Sus binarios se incorporan al
ejecutable en tiempo de compilación y la instalación la implementa el proyecto.

## 2. Dependencia de build

CMake busca los archivos del paquete SYSLINUX en las rutas habituales:

```text
/usr/lib/syslinux/modules/bios/ldlinux.bss
/usr/lib/syslinux/modules/bios/ldlinux.sys
/usr/lib/syslinux/mbr/mbr.bin
```

Las rutas exactas cambian entre distribuciones; CMake prueba varias y también
admite una ruta explícita:

```bash
cmake -S . -B build -DBOOTEABLE_SYSLINUX_DIR=/ruta/a/syslinux
```

Si no se encuentran:

- el build de la aplicación puede continuar para los modos `Builtin`, `Raw` y
  extracción UEFI;
- la extracción BIOS queda deshabilitada;
- `booteable-image prepare --boot bios` falla con un mensaje que indica instalar
  el paquete:

```bash
sudo apt install syslinux syslinux-common
```

Para la entrega completa, la compilación de referencia debe encontrar SYSLINUX y
las pruebas BIOS deben ejecutarse.

## 3. Incrustación

`tools/embed-bootloaders.py` genera:

```text
build/generated/EmbeddedBootloaders.hpp
build/generated/EmbeddedBootloaders.cpp
```

con:

- arreglo de bytes para cada binario;
- tamaño;
- SHA-256;
- indicador `kSyslinuxAvailable`.

El binario no lee archivos de SYSLINUX en runtime.

## 4. Instalación

`SyslinuxBootProvisioner` recibe:

- volumen de arranque ya formateado en FAT16/FAT32;
- partición MBR activa;
- árbol de archivos de la ISO;
- configuración de la ISO;
- fuente de escritura del medio.

Pasos:

1. Verificar que el esquema sea MBR. Si es GPT, rechazar.
2. Copiar `ldlinux.sys` al raíz del volumen en clústeres contiguos.
3. Escribir el boot sector del volumen con `ldlinux.bss`.
4. Parchear el boot sector con la geometría real: sector lógico, cantidad de
   sectores, ubicación de `ldlinux.sys` y parámetros que SYSLINUX espera.
5. Escribir `mbr.bin` en el LBA 0 y la tabla MBR con la partición activa.
6. Copiar `syslinux.cfg` y los módulos `.c32` necesarios.
7. Copiar kernel, initrd y archivos de la ISO.
8. Ajustar rutas de configuración si la ISO usa rutas absolutas que no coinciden
   con el árbol extraído.
9. Verificar boot sector, MBR, `ldlinux.sys`, configuración y hashes.

El parcheo se implementa siguiendo el formato documentado por SYSLINUX. No se
copia el boot sector de la ISO porque su geometría y su sistema de archivos no
coinciden con el medio nuevo.

## 5. Configuración

La ISO puede traer:

- `isolinux/isolinux.cfg`;
- `boot/isolinux/isolinux.cfg`;
- `syslinux.cfg`;
- `isolinux/ldlinux.c32`;
- `isolinux/menu.c32`;
- `isolinux/vesamenu.c32`.

Se copia la configuración como `syslinux.cfg` en el raíz y se conservan los
módulos referenciados. Las rutas absolutas (`/casper/vmlinuz`) se mantienen si el
árbol extraído respeta esa raíz; si no, se reescriben de forma controlada y se
registra la transformación.

## 6. Límites

- Solo MBR.
- Solo FAT16/FAT32.
- No exFAT.
- No GPT.
- No Windows.
- No ISOs sin configuración ni módulos de SYSLINUX.

## 7. Verificación

Después de escribir:

1. Leer el boot sector y comprobar la firma y los parámetros esperados.
2. Leer el MBR y comprobar la partición activa y `mbr.bin`.
3. Verificar que `ldlinux.sys` está en el clúster esperado y con el hash
   correcto.
4. Verificar `syslinux.cfg` y los módulos.
5. Verificar kernel/initrd.
6. Arrancar en QEMU con SeaBIOS y buscar un marcador de la fixture.

## 8. Pruebas

- `test_syslinux_boot`: instala SYSLINUX en una imagen FAT16 y FAT32 y verifica
  boot sector, MBR y archivos.
- `qemu_boot_bios_iso`: arranca la imagen extraída con SeaBIOS y busca
  `BOOTEABLE-BIOS-OK` en serie.
- Prueba manual con Debian netinst o Alpine en un equipo BIOS/CSM autorizado.

## 9. Riesgos

| Riesgo | Mitigación |
|---|---|
| SYSLINUX no está instalado en la máquina de build | CMake detecta y documenta; la entrega de referencia lo instala |
| Parcheo incorrecto del boot sector | Pruebas con fixture y QEMU; verificación de hashes |
| Configuraciones con rutas absolutas | Reescritura controlada y registro de cambios |
| Firmware BIOS antiguo | Probar en el equipo de laboratorio; documentar el resultado |
| BIOS + GPT | Rechazado explícitamente |
