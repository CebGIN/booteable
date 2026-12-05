# Perfiles de imagen · Parte 2

## 1. Detección

`ImageProbe` no confía en la extensión del archivo. Lee cabeceras y estructuras:

| Señal | Dónde se busca | Resultado |
|---|---|---|
| `CD001` | offset `16 × 2048 = 0x8000` | ISO9660 |
| `BEA01` / `NSR02` / `NSR03` | área de UDF | Firma UDF; solo advertencia |
| `EFI PART` | LBA 1 con sector 512 o 4096 | GPT |
| `0x55AA` + tabla de particiones | LBA 0 | MBR |
| Boot Record El Torito | descriptor de volumen | Arranque BIOS/UEFI |
| `isolinux.bin` | árbol ISO9660 | Cargador BIOS SYSLINUX |
| `EFI/BOOT/BOOTX64.EFI` | árbol ISO9660 | Arranque UEFI |

La inspección devuelve `ImageInfo` con:

- `kind`: `Iso9660`, `IsoHybrid`, `RawGpt`, `RawMbr`, `Udf` o `Unknown`;
- `boot`: `None`, `Bios`, `Uefi` o ambos;
- cargadores encontrados;
- tamaño y límites de archivos;
- advertencias.

UDF solo se detecta por firma. No se parsea: una ISO UDF-only se rechaza en
extracción y se puede copiar en raw.

## 2. Perfil Linux

### 2.1 Estructura esperada

- ISO9660 con Joliet y, opcionalmente, Rock Ridge.
- El Torito con entrada BIOS y/o UEFI.
- Árbol de archivos con kernel, initrd, squashfs y configuración.

### 2.2 Arranque UEFI

Se acepta si existe:

1. `EFI/BOOT/BOOTX64.EFI` visible en el árbol ISO9660, o
2. una ruta equivalente declarada por el perfil de la imagen.

No se parsean imágenes FAT de El Torito. Si el cargador solo está dentro de
`efiboot.img`, la extracción se rechaza con un mensaje que sugiere raw.

Se copian al volumen de arranque:

- el cargador EFI;
- su configuración (`grub.cfg`, `loopback.cfg`, etc.);
- el kernel/initrd y los archivos que el cargador necesita antes de montar el
  resto.

### 2.3 Arranque BIOS

Se acepta si la ISO contiene:

- `isolinux/isolinux.bin` o `boot/isolinux/isolinux.bin`;
- `isolinux/isolinux.cfg` o `syslinux.cfg`;
- los módulos `.c32` necesarios;
- kernel/initrd.

`SyslinuxBootProvisioner` instala SYSLINUX en MBR + FAT16/FAT32. No se acepta
BIOS + GPT.

### 2.4 Nombres

- Se usa Joliet para nombres largos y Rock Ridge `NM` como respaldo.
- No se soportan multi-extent, `CE`, `SL`, `PX` ni `TF`.
- Si un nombre no se puede representar en FAT o hay colisión, se rechaza la
  extracción con la lista de rutas afectadas.

### 2.5 Límites

- Un archivo mayor a 4 GiB − 1 no entra en FAT32/FAT16.
- Si el archivo es necesario para el arranque, la extracción se rechaza.
- FAT16 se deshabilita si el volumen no entra.

## 3. ISOs híbridas

Una ISO híbrida contiene MBR y El Torito. En modo raw se copia completa y el
firmware decide. En modo extracción:

- se detecta su soporte BIOS/UEFI;
- se puede elegir un esquema y FS distintos;
- el resultado no conserva la estructura original;
- si la ISO solo arranca por una ruta que no se puede instalar en el FS elegido,
  se rechaza.

## 4. Perfiles no soportados

- UDF-only.
- Windows como perfil específico.
- ISO multi-sesión.
- ISOs con cifrado o compresión propietaria no documentada.
- ISOs con nombres que no se pueden representar en FAT.
- ISOs con colisiones de nombres después de la conversión a FAT.
- Cargadores UEFI que solo existen dentro de una imagen FAT de El Torito.

## 5. Raw genérico

Raw no necesita un perfil específico:

- copia la imagen completa;
- verifica SHA-256 de los bytes copiados;
- detecta GPT/MBR/ISO para mostrar compatibilidad aproximada;
- si la imagen no se reconoce, advierte y permite continuar;
- no extrae archivos ni configura arranque.

Esto permite escribir imágenes Windows u otras ISOs sin agregar un perfil
Windows al alcance.

## 6. Fixtures

`tools/make-test-iso.py` genera una ISO determinista con:

- ISO9660 + Joliet;
- Rock Ridge `NM` opcional;
- El Torito BIOS y UEFI;
- árbol `EFI/BOOT/BOOTX64.EFI`;
- `isolinux.bin`, `isolinux.cfg` y módulos de prueba;
- archivos de distinto tamaño para probar límites.

Las fixtures no se descargan en las pruebas. Las ISOs reales (Debian, Alpine)
se usan en la aceptación manual o en pruebas opcionales.
