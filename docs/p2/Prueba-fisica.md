# Prueba física · Parte 2

Esta prueba se ejecuta en un equipo de laboratorio autorizado. No se usan discos
del sistema ni equipos ajenos. La USB debe ser dedicada y su contenido debe estar
respaldado o no ser necesario.

**Estado WP16:** checklist completo y listo; ejecución **pendiente**. Antes de
conectar cualquier USB pasaron las 46 suites headless y los arranques UEFI/BIOS
en QEMU (ver [`Evidencias.md`](Evidencias.md)). No se manipuló hardware en el
entorno de integración, así que ningún caso P2-Fxx se reporta como realizado.

## 1. Materiales

- USB de laboratorio de al menos 8 GB.
- Equipo con UEFI y, si es posible, modo BIOS/CSM.
- ISO Linux pequeña (Debian netinst o Alpine).
- Fixture Linux generada por el proyecto.
- Equipo o lector para recuperar la USB si queda incompleta.
- Cámara o captura de pantalla para la evidencia.

## 2. Preparación

1. Anotar modelo, serie, capacidad y `by-id` de la USB.
2. Verificar que la USB no contiene datos necesarios.
3. Confirmar que el equipo de prueba admite UEFI y, si se va a probar BIOS,
   que tiene CSM/BIOS habilitado y autorizado.
4. Verificar que Secure Boot está desactivado o que se usará un equipo donde
   esté permitido. La herramienta no modifica Secure Boot.
5. Ejecutar la TUI con `sudo ./build/booteable`.
6. Confirmar que sin la casilla marcada no se escribe nada.

## 3. Casos

### P2-F01 · Raw UEFI

- Imagen: ISO Linux híbrida.
- Modo: raw.
- Destino: UEFI.
- Esperado: la USB aparece en el menú UEFI y arranca el contenido de la ISO.
- Evidencia: marca/modelo de la USB, imagen y hash, captura del arranque.

### P2-F02 · Raw BIOS

- Imagen: ISO Linux híbrida.
- Modo: raw.
- Destino: BIOS/CSM.
- Esperado: la USB arranca en modo BIOS.
- Evidencia: captura del firmware y del cargador de la ISO.

### P2-F03 · ISO Linux extraída a UEFI

- Imagen: Debian netinst o Alpine.
- Modo: extracción.
- Esquema: GPT o MBR.
- Arranque: UEFI.
- FS: FAT32.
- Esperado: el medio arranca y llega al menú/instalador de la ISO.
- Evidencia: configuración mostrada en la confirmación y captura del arranque.

### P2-F04 · ISO Linux extraída a BIOS

- Imagen: Debian netinst o Alpine con isolinux.
- Modo: extracción.
- Esquema: MBR.
- Arranque: BIOS.
- FS: FAT32 y, si entra, FAT16.
- Esperado: SYSLINUX arranca y llega al menú/instalador.
- Evidencia: captura del menú y del firmware en modo BIOS.

### P2-F05 · FAT16

- Imagen: ISO Linux pequeña.
- Modo: extracción.
- Esquema: MBR.
- Arranque: BIOS o UEFI.
- FS: FAT16.
- Esperado: una sola partición FAT16, con el cargador y los archivos.
- Verificar que FAT16 se deshabilita si el volumen no entra.
- Evidencia: tabla de particiones y mensaje de validación.

### P2-F06 · Raw genérico

- Imagen: ISO Linux híbrida.
- Modo: raw.
- Esperado: la imagen se copia y verifica; el arranque lo define la imagen.
- Evidencia: hash y captura del arranque.

### P2-F07 · Rechazo de combinaciones

Comprobar que la UI rechaza con motivo:

- BIOS + GPT.
- ISO sin cargador UEFI.
- ISO sin cargador BIOS.
- ISO UDF-only.
- Destino demasiado pequeño.
- Archivo mayor al límite del FS.
- FAT16 que no entra en el volumen.

### P2-F08 · Cancelación

- Iniciar una preparación.
- Cancelar durante el formateo o la copia.
- Esperado: resultado `Cancelado` o `Incompleto`, nunca `Verificado`.
- Verificar que la USB no se presenta como lista.

### P2-F09 · Desconexión

- Iniciar una preparación.
- Retirar la USB durante la escritura.
- Esperado: `Desconectado`/`Incompleto`, sin éxito.
- Verificar que la aplicación no se cae.

### P2-F10 · Cierre limpio

- Terminar o cancelar.
- Verificar que no quedan procesos, montajes ni descriptores.
- Verificar que la USB se puede volver a montar o preparar.

## 4. Registro

Para cada caso anotar:

```text
Caso:
Fecha:
Equipo:
Firmware:
USB (modelo/serie/capacidad):
Imagen (nombre/tamaño/hash):
Modo/esquema/arranque/FS:
Resultado:
Captura/evidencia:
Observaciones:
```

## 5. Criterios de aceptación

- Los casos P2-F01 a P2-F06 arrancan en el equipo de prueba.
- Los rechazos de P2-F07 son claros y no escriben.
- P2-F08 y P2-F09 no declaran éxito.
- No se modifican discos internos ni opciones de Secure Boot.
- La USB se puede recuperar o volver a preparar al terminar.

## 6. Seguridad

- Nunca usar el disco que contiene `/` o `/boot`.
- Confirmar dos veces el dispositivo antes de escribir.
- Usar una USB dedicada.
- No desactivar Secure Boot en equipos ajenos.
- No probar con datos irrecuperables.
- Si algo no coincide, detener la prueba y registrar el resultado.
