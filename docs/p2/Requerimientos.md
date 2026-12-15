# Requerimientos · Parte 2

> **Alcance acortado:** FAT32 + FAT16, sin exFAT ni perfil Windows específico.
> Raw sigue siendo genérico y puede copiar cualquier imagen completa. Se
> mantienen MBR/GPT, BIOS/UEFI, opciones de formato, validación, capacidad,
> confirmación, progreso, cancelación, sincronización y verificación.

## 1. Objetivo

Construir un preparador de medios USB booteables que permita elegir una imagen
de sistema operativo, un dispositivo y una configuración de preparación, y que
aplique realmente esa configuración sobre la USB: particionado, formato, copia de
archivos, configuración de arranque, sincronización y verificación.

La aplicación conserva el modo de la parte 1 (imagen GPT/FAT32 con programa de
arranque propio) y agrega dos modos nuevos:

- **Raw**: copia una imagen completa al dispositivo, conservando su estructura.
- **Extracción ISO**: lee una ISO compatible, crea las particiones y el sistema
  de archivos elegidos, copia los archivos y configura BIOS o UEFI.

## 2. Requerimientos funcionales

### RF-P2-01 · Selección de dispositivo

La aplicación lista las unidades disponibles con, al menos:

- ruta (`/dev/sdX`);
- modelo;
- número de serie;
- capacidad;
- transporte y carácter extraíble;
- `by-id`;
- particiones y puntos de montaje;
- veredicto de la política de seguridad.

El usuario selecciona una USB y la aplicación vuelve a comprobar su identidad
antes de abrirla y después de cerrarla. Se mantienen las reglas de la parte 1:
solo USB extraíble, con identidad estable, que no contenga `/` ni `/boot`, sin
holders de LVM/RAID y con capacidad suficiente.

### RF-P2-02 · Selección de imagen

La aplicación permite elegir un archivo de imagen y muestra:

- nombre y ruta;
- tamaño;
- tipo detectado (ISO9660, GPT, MBR, híbrida, UDF);
- estructura de arranque detectada (BIOS, UEFI, ambas);
- sistema de archivos o particiones que contiene, cuando se puede determinar;
- información de compatibilidad: modos, esquemas y destinos admitidos;
- advertencias y motivos de rechazo.

La inspección no modifica la imagen ni requiere privilegios.

### RF-P2-03 · Modos de preparación

La aplicación ofrece tres modos:

1. **Integrado P1**: imagen GPT/FAT32 con el programa de arranque propio.
2. **Raw**: copia la imagen completa al dispositivo.
3. **Extracción ISO**: extrae archivos y configura el arranque.

En modo raw, las opciones de particionado y formato están deshabilitadas y se
explica que la estructura la define la imagen. En modo extracción, las opciones
seleccionadas se aplican realmente al medio.

### RF-P2-04 · Esquema de partición

En modo extracción se puede elegir **MBR** o **GPT**. La elección se valida
contra la imagen, el destino de arranque y el sistema de archivos:

- UEFI admite GPT y MBR.
- BIOS con SYSLINUX solo admite MBR.
- BIOS + GPT se rechaza con el motivo “requiere BIOS Boot Partition y un
  cargador compatible; usá MBR”.

### RF-P2-05 · Destino de arranque

La aplicación permite elegir **BIOS** o **UEFI** según la compatibilidad de la
imagen y de la configuración. Si una imagen solo arranca en un modo, el otro
queda deshabilitado con el motivo concreto. En modo raw, el destino se detecta y
se muestra; no se altera la imagen.

### RF-P2-06 · Sistema de archivos

Se ofrecen dos sistemas:

- **FAT32**: volumen de arranque por defecto; archivos de hasta 4 GiB − 1.
- **FAT16**: volumen de arranque para medios pequeños; límite de volumen según
  el tamaño de clúster.

Una sola partición contiene el cargador, los archivos y el resto del contenido.
No hay partición de datos separada.

### RF-P2-07 · Opciones de formato

Según el sistema de archivos y el tamaño del volumen, se puede configurar:

- etiqueta del volumen;
- tamaño de unidad de asignación (clúster);
- formato rápido o completo.

El formato completo escribe ceros en la región de datos y debe informar progreso
y permitir cancelación. El formato rápido solo escribe metadatos. Las
combinaciones inválidas de clúster, volumen o etiqueta se rechazan con motivo.

### RF-P2-08 · Validación de configuración

Cada cambio de imagen, dispositivo, modo o destino actualiza las opciones
disponibles. La aplicación:

- deshabilita las combinaciones incompatibles;
- muestra el motivo de cada rechazo;
- impide iniciar la preparación si el plan no es válido;
- no deja que la UI invente reglas que el dominio no aplica.

La validación es una función pura sobre la configuración, la información de la
imagen y el plan de medio.

### RF-P2-09 · Comprobación de capacidad y límites

Antes de escribir, la aplicación calcula:

- tamaño de la imagen o de los archivos a copiar;
- overhead de tablas de particiones, alineación, FAT, directorios y metadatos;
- espacio libre resultante;
- tamaño máximo de archivo del sistema de archivos elegido;
- cantidad de archivos y colisiones de nombres.

Si no hay espacio o un archivo supera el límite, se rechaza con los valores
concretos. Ejemplo: un archivo de la ISO mayor a 4 GiB − 1 en FAT32/FAT16.

### RF-P2-10 · Confirmación antes de borrar

Antes de abrir el dispositivo se muestra un resumen completo:

- dispositivo, modelo, serie y capacidad;
- imagen y hash;
- modo, esquema, destino de arranque y sistema de archivos;
- etiqueta, clúster y tipo de formato;
- espacio requerido y disponible;
- advertencia de pérdida total de datos;
- casilla de confirmación y botón de acción.

Sin la casilla marcada y la confirmación explícita no se abre el dispositivo ni
se escribe un solo byte.

### RF-P2-11 · Preparación real

La preparación realiza, en orden:

1. inspección de la imagen y planificación;
2. validación de destino, seguridad y capacidad;
3. desmontaje de las particiones del destino;
4. apertura exclusiva del dispositivo;
5. escritura de tablas de particiones;
6. formateo del volumen o volúmenes;
7. copia de archivos y configuración del cargador;
8. sincronización;
9. relectura y verificación.

No se delega la preparación a `parted`, `mkfs.*`, `dd`, `7z`, `xorriso` ni a
otro grabador. Las operaciones las ejecuta el código del proyecto usando
syscalls y APIs del sistema operativo.

### RF-P2-12 · Progreso

La interfaz muestra:

- etapa actual;
- porcentaje y bytes cuando corresponda;
- cantidad de archivos copiados;
- mensajes de la operación;
- resultado parcial.

La UI sigue operativa durante la preparación. El hilo de trabajo no bloquea el
dibujo ni la entrada.

### RF-P2-13 · Cancelación

Se puede cancelar antes de empezar o durante la operación. La cancelación:

- se atiende entre bloques, archivos y etapas;
- intenta sincronizar y cerrar el dispositivo;
- deja el resultado como **Cancelado** o **Incompleto**, nunca como verificado;
- informa que el medio puede quedar inservible.

### RF-P2-14 · Sincronización y verificación

Al terminar la escritura se ejecuta `fsync` y, cuando corresponde,
`BLKFLSBUF`. Después se verifica según el modo:

- **Raw**: se releen los bytes copiados y se compara SHA-256 contra la imagen.
- **Extracción ISO**: se verifican tablas de particiones, BPB, FAT/bitmap,
  árbol de directorios, archivos copiados, hashes y archivos de arranque.

El resultado solo es **Verificado** si la relectura coincide. Una cancelación o
un error deja el medio como incompleto.

### RF-P2-15 · Manejo de errores

La aplicación informa con mensajes claros:

- falta de permisos;
- destino inválido o desconectado;
- capacidad insuficiente;
- imagen no reconocida o no compatible;
- archivo que supera el límite del sistema de archivos;
- fallo de lectura, escritura, sincronización o verificación;
- error al desmontar;
- error al instalar el cargador.

Cada mensaje indica dispositivo, etapa y resultado. Los detalles técnicos
(`errno`) se muestran en una línea secundaria. Nunca se declara éxito ante un
fallo.

### RF-P2-16 · Arranque comprobable

El medio preparado debe iniciar el contenido seleccionado en un equipo
compatible con la configuración elegida. La verificación incluye:

- prueba virtual UEFI con OVMF;
- prueba virtual BIOS con SeaBIOS;
- prueba física en un equipo de laboratorio autorizado;
- prueba de una ISO Linux extraída en UEFI y BIOS.

La aplicación no puede demostrar por sí sola que un firmware ajeno arrancará, por
eso registra el resultado de QEMU y de la prueba física como evidencia separada.

## 3. Restricciones

### RNF-P2-01 · Plataforma

Preparador en Linux x86_64, C++17, CMake. La TUI usa GuayabaTUIEngine. El modo
raw y la extracción escriben dispositivos de bloque Linux.

### RNF-P2-02 · Sin herramientas externas en runtime

El binario no ejecuta `system()`, `popen()` ni binarios externos para detectar,
particionar, formatear, copiar, sincronizar o verificar. Las fixtures y los
scripts de prueba pueden usar Python en build/test, nunca en la preparación.

### RNF-P2-03 · SYSLINUX en build

El arranque BIOS necesita los binarios de SYSLINUX (`ldlinux.bss` como VBR,
`ldlinux.sys` como plantilla, `mbr.bin`, `ldlinux.c32` y `memdisk`). Se guardan
en `assets/syslinux/` y se incorporan al binario en tiempo de compilación. Si
falta un archivo, CMake falla con un mensaje que indica cómo restaurarlo.

### RNF-P2-04 · Seguridad de datos

Se usa una USB dedicada de laboratorio. La aplicación no hace respaldos, advierte
la pérdida total y exige confirmación explícita. No se modifican discos del
sistema ni claves de Secure Boot.

### RNF-P2-05 · Núcleo headless

El dominio, la inspección de imágenes, los sistemas de archivos, las particiones
y la verificación se prueban contra archivos regulares, sin root, sin red y sin
USB real.

### RNF-P2-06 · Presupuesto de pruebas

Las suites headless deben mantenerse razonablemente rápidas. Las pruebas QEMU son
opcionales y se serializan porque comparten OVMF/SeaBIOS y el log serie.

### RNF-P2-07 · Reproducibilidad

Las fixtures de ISO y las imágenes de prueba son deterministas. Los GUID y las
fechas de las imágenes integradas P1 se mantienen fijos. Las imágenes extraídas
pueden usar GUID deterministas de prueba.

## 4. Perfiles de imagen

### 4.1 Linux

- ISO9660 con Joliet y, opcionalmente, Rock Ridge `NM`.
- El Torito con entrada BIOS y/o UEFI.
- Arranque UEFI: `EFI/BOOT/BOOTX64.EFI` visible en el árbol ISO.
- Arranque BIOS: `isolinux`/`syslinux` con configuración y módulos.
- Kernel, initrd y squashfs/sistema de archivos copiados a la misma partición.

No se parsean imágenes FAT de El Torito ni multi-extensión de ISO9660. Si el
cargador UEFI solo existe dentro de `efiboot.img`, la extracción se rechaza y se
sugiere raw.

### 4.2 Híbridas

Una ISO híbrida contiene MBR y El Torito. En raw se copia tal cual. En extracción
se detecta su soporte BIOS/UEFI, pero la estructura del medio la decide el plan
elegido, no la ISO.

### 4.3 Raw genérico

Raw no requiere un perfil específico. Copia cualquier imagen y verifica SHA-256.
Si la imagen no se reconoce, advierte y permite continuar; no configura arranque
ni extrae archivos. Esto cubre imágenes Windows u otras ISOs sin agregar un
perfil Windows al alcance.

## 5. Pruebas de aceptación

| Prueba | Tipo | Qué demuestra |
|---|---|---|
| **P2-01 · Detección de imagen** | unitaria | `inspect` reconoce ISO9660, GPT, MBR, híbrida, firma UDF y soporte BIOS/UEFI |
| **P2-02 · ISO9660** | unitaria | PVD, Joliet, Rock Ridge `NM` y árbol de archivos |
| **P2-03 · El Torito** | unitaria | Catálogo, plataforma y entrada BIOS/UEFI |
| **P2-04 · FAT16/FAT32** | unitaria | BPB, FAT, LFN, clústeres, rápido/completo y 4 GiB − 1 |
| **P2-05 · MBR/GPT** | unitaria | Alineación, tipos y respaldo GPT |
| **P2-06 · Capacidad** | unitaria | Rechazo por espacio y por archivo demasiado grande |
| **P2-07 · Validación** | unitaria | Matriz de combinaciones y motivos |
| **P2-08 · Medio extraído** | integración | Construir, verificar y corromper una imagen extraída |
| **P2-09 · Raw** | integración | Copiar, sincronizar y verificar en archivo regular |
| **P2-10 · Cancelación** | integración | Dejar `Incomplete` y no verificado |
| **P2-11 · Desconexión** | integración | Simular `ENODEV`/`ENXIO` |
| **P2-12 · UI** | unitaria | Pantallas, opciones dinámicas y layouts 80×24/120×40 |
| **P2-13 · Arranque UEFI** | integración opcional | QEMU + OVMF arranca la imagen extraída |
| **P2-14 · Arranque BIOS** | integración opcional | QEMU + SeaBIOS arranca la imagen extraída |
| **P2-15 · Prueba física** | manual | La USB arranca en el equipo de laboratorio |

## 6. Fuera de alcance de esta entrega

- exFAT.
- Windows como perfil específico.
- UDF como origen extraíble.
- Split WIM (`install.swm`) y compresión/repackaging de WIM.
- Escritor NTFS y driver UEFI NTFS.
- BIOS + GPT.
- Multi-extensión de ISO9660 y atributos POSIX (`SL`, `PX`, `TF`, `CE`).
- CLI completa y wizard de seis pasos como interfaz principal. El navegador de
  archivos se incorporó al flujo único de la TUI.
- Secure Boot, firma Authenticode, MOK y `sbsign`.
- Instalación de un sistema operativo, persistencia, multiboot o arranque ARM.
- Preparación de varias USB en paralelo.

## 7. Trazabilidad

| Requerimiento | WP | Prueba |
|---|---|---|
| RF-P2-01 | WP8, WP13, WP14 | P2-07, `test_ui_flow_p2` |
| RF-P2-02 | WP9, WP15 | P2-01, P2-02, P2-03 |
| RF-P2-03 | WP8, WP13, WP14 | P2-07, P2-08, P2-09 |
| RF-P2-04 | WP11 | P2-05, P2-07 |
| RF-P2-05 | WP11, WP12 | P2-07, P2-13, P2-14 |
| RF-P2-06 | WP10 | P2-04, P2-07 |
| RF-P2-07 | WP10 | P2-04 |
| RF-P2-08 | WP8, WP13, WP14 | P2-07, P2-12 |
| RF-P2-09 | WP8, WP10, WP11 | P2-06 |
| RF-P2-10 | WP13, WP14 | P2-12 |
| RF-P2-11 | WP11, WP12, WP13, WP14 | P2-08, P2-09 |
| RF-P2-12 | WP13, WP14 | P2-12 |
| RF-P2-13 | WP13, WP14 | P2-10 |
| RF-P2-14 | WP11, WP13 | P2-08, P2-09 |
| RF-P2-15 | WP8, WP13, WP14 | P2-07, P2-11 |
| RF-P2-16 | WP12, WP15 | P2-13, P2-14, P2-15 |
