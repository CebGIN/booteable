# Guion de demo · Parte 2

## 1. Objetivo

Mostrar que el preparador:

- elige dispositivo e imagen;
- aplica realmente un modo, un esquema, un destino de arranque y un FS;
- valida combinaciones incompatibles;
- copia, sincroniza y verifica;
- arranca el medio en UEFI y BIOS;
- conserva el modo de la parte 1.

## 2. Preparación de la demo

1. Tener una USB de laboratorio limpia.
2. Tener una ISO Linux pequeña (Debian netinst o Alpine).
3. Generar la fixture:

```bash
python3 tools/make-test-iso.py --output build/test-linux.iso
```

4. Verificar que el build incluye SYSLINUX para la demo BIOS.
5. Tener QEMU/OVMF si se va a mostrar el arranque virtual.

## 3. Guion

### 3.1 Imagen integrada (modo P1)

- Abrir `sudo ./build/booteable`.
- Mostrar que la primera fila de la fuente es **Imagen integrada BOOTEABLE**.
- Elegir la USB.
- Confirmar y preparar.
- Mostrar el resultado verificado.
- (Opcional) arrancar en UEFI y mostrar `BOOTEABLE-BOOT-OK`.
- (Opcional) `F8` en el rail y exportar la imagen de 64 MiB.

Mensaje: “La entrega de la parte 1 es una fuente más del mismo flujo.”

### 3.2 Inspección de una ISO

- En el navegador de fuentes, entrar a la carpeta `build/`.
- Elegir `test-linux.iso` con `Enter` (o escribir la ruta en la barra inferior).
- Mostrar:
  - tamaño;
  - tipo ISO9660;
  - soporte BIOS/UEFI;
  - cargadores encontrados;
  - límites de archivo;
  - que el modo pasó solo a *Extraer ISO*.

Mensaje: “La aplicación no confía en la extensión: inspecciona la estructura.”

### 3.3 Extracción Linux a UEFI

- Modo: extracción ISO.
- Esquema: GPT.
- Arranque: UEFI.
- FS: FAT32.
- Etiqueta: `BOOTLAB`.
- Confirmar y preparar.
- Mostrar etapas: particionar, formatear, copiar, configurar arranque,
  sincronizar, verificar.
- Mostrar resultado verificado.
- Arrancar en QEMU/OVMF o en el equipo UEFI.

Mensaje: “La configuración elegida se aplicó al medio y se verificó.”

### 3.4 Extracción Linux a BIOS

- Modo: extracción ISO.
- Esquema: MBR.
- Arranque: BIOS.
- FS: FAT32 o FAT16.
- Preparar y arrancar en SeaBIOS/equipo BIOS.

Mensaje: “BIOS usa MBR + SYSLINUX; GPT + BIOS se rechaza.”

### 3.5 Rechazos

Mostrar que la UI rechaza con motivo:

- BIOS + GPT.
- ISO sin cargador UEFI.
- ISO sin cargador BIOS.
- ISO UDF-only.
- Destino demasiado pequeño.
- Archivo mayor a 4 GiB − 1.

Mensaje: “No se promete compatibilidad que no existe.”

### 3.6 Raw genérico

- Elegir una ISO híbrida en el navegador.
- Cambiar la fila **Modo** a *Copiar en bruto* (la autodetección propone
  *Extraer ISO*).
- Mostrar que particionado y formato quedan deshabilitados.
- Preparar y verificar.
- Arrancar en UEFI o BIOS según la imagen.

Mensaje: “Raw conserva la imagen; no se extrae ni se configura nada.”

### 3.7 Cancelación

- Iniciar una preparación.
- Cancelar durante el formateo o la copia.
- Mostrar `Cancelado`/`Incompleto`.
- Verificar que no se muestra “Verificado”.

Mensaje: “Una operación incompleta no se presenta como exitosa.”

### 3.8 Reproducción headless (sin USB)

Esta secuencia acompaña la demo cuando no hay hardware disponible y es la que
se usó para la evidencia de WP16:

```bash
cmake -S . -B build-wp16-final -DCMAKE_BUILD_TYPE=Debug
cmake --build build-wp16-final -j4
ctest --test-dir build-wp16-final -j4 --output-on-failure   # 46/46

# Inspección y preparación sobre archivos regulares
./build-wp16-final/booteable-image inspect --image build-wp16-final/wp12-boot.iso
./build-wp16-final/booteable-image prepare --device build-wp16-final/demo.img \
  --image build-wp16-final/wp12-boot.iso --mode iso --scheme gpt \
  --boot uefi --fs fat32 --size-mb 64 --yes

# Arranques reales: UEFI sobre GPT y BIOS sobre MBR
bash tools/test-qemu-boot-media.sh ./build-wp16-final/booteable-image python3 \
  build-wp16-final uefi gpt fat32
bash tools/test-qemu-boot-media.sh ./build-wp16-final/booteable-image python3 \
  build-wp16-final bios mbr fat16
```

Marcadores esperados: `BOOTEABLE-BOOT-OK` en UEFI y `BOOTEABLE-BIOS-OK` en BIOS.
Los hashes de la fixture y de los cuatro medios están en
[`Evidencias.md`](Evidencias.md). La demo física se ejecuta después con el
checklist de [`Prueba-fisica.md`](Prueba-fisica.md).

## 4. Cierre

Resumir:

- tres modos;
- dos sistemas de archivos: FAT32 y FAT16;
- MBR/GPT y BIOS/UEFI con validación;
- raw y extracción;
- verificación y cancelación honestas;
- pruebas virtuales y físicas.

## 5. Frases clave

- “La imagen se inspecciona, no se adivina.”
- “La capacidad y los límites se calculan antes de escribir.”
- “El volumen de arranque es FAT32 o FAT16.”
- “BIOS + GPT no se soporta y se rechaza con motivo.”
- “Raw copia cualquier imagen, pero no configura su arranque.”
- “Sin verificación no hay éxito.”
