# Matriz de compatibilidad · Parte 2

La matriz es normativa: la UI y el dominio deben aplicar exactamente estas
reglas. Una celda “Rechazado” produce un `ValidationIssue` con motivo antes de
abrir el dispositivo.

Alcance acortado: **FAT32 + FAT16**, sin exFAT ni perfil Windows específico.

## 1. Modos

| Modo | Particionado | Formato | Copia | Arranque |
|---|---|---|---|---|
| `Builtin` | GPT + ESP FAT32 fija | FAT32 de P1 | `BOOTX64.EFI` incrustado | UEFI |
| `Raw` | El de la imagen | El de la imagen | Imagen completa 1:1 | Detectado |
| `IsoExtract` | MBR o GPT elegido | FAT16/FAT32 elegido | Archivos de la ISO | BIOS o UEFI elegido |

En `Raw`, las opciones de esquema, arranque y FS son informativas o están
deshabilitadas. En `IsoExtract`, se aplican al medio.

## 2. Esquema y destino

| Esquema | Destino | Estado | Motivo |
|---|---|---|---|
| GPT | UEFI | Soportado | ESP FAT32 y arranque UEFI estándar |
| GPT | BIOS | **Rechazado** | Requiere BIOS Boot Partition y un cargador tipo GRUB; SYSLINUX no arranca GPT |
| MBR | UEFI | Soportado | UEFI puede leer una partición FAT activa en MBR |
| MBR | BIOS | Soportado | SYSLINUX en MBR + FAT16/FAT32 |

## 3. Sistemas de archivos

| FS | Arranque UEFI | Arranque BIOS | Archivo máximo | Volumen máximo | Observaciones |
|---|---|---|---|---|---|
| FAT32 | Sí | Sí | 4 GiB − 1 | Muy grande; mínimo 65 525 clústeres | Volumen de arranque por defecto |
| FAT16 | Sí | Sí | 4 GiB − 1 | Hasta 4 GiB según clúster | Solo medios pequeños; se deshabilita si no entra |

Una sola partición contiene el cargador, los archivos y el resto del contenido.
No hay partición de datos separada.

## 4. Matriz completa

| # | Modo | Esquema | Arranque | FS | Perfil de imagen | Resultado |
|---|---|---|---|---|---|---|
| 1 | Builtin | GPT | UEFI | FAT32 | Programa propio P1 | Soportado |
| 2 | Raw | Imagen | Detectado | Imagen | ISO Linux híbrida | Soportado |
| 3 | Raw | Imagen | Detectado | Imagen | Imagen no reconocida | Soportado con advertencia; se copia tal cual |
| 4 | Raw | Imagen | Detectado | Imagen | ISO solo UEFI | Soportado si el firmware es UEFI |
| 5 | Raw | Imagen | Detectado | Imagen | ISO solo BIOS | Soportado si el firmware es BIOS |
| 6 | IsoExtract | GPT | UEFI | FAT32 | Linux | Soportado |
| 7 | IsoExtract | MBR | UEFI | FAT32 | Linux | Soportado |
| 8 | IsoExtract | MBR | BIOS | FAT32 | Linux con isolinux/syslinux | Soportado con SYSLINUX |
| 9 | IsoExtract | MBR | BIOS | FAT16 | Linux con isolinux/syslinux | Soportado si el volumen entra en FAT16 |
| 10 | IsoExtract | GPT | BIOS | Cualquiera | Cualquiera | Rechazado: BIOS + GPT |
| 11 | IsoExtract | Cualquiera | Cualquiera | Cualquiera | ISO sin cargador del destino | Rechazado con motivo |
| 12 | IsoExtract | Cualquiera | Cualquiera | Cualquiera | ISO UDF-only | Rechazado: sin parser UDF |

## 5. Reglas de capacidad

La validación calcula:

```text
required = payload
         + partición y alineación
         + FAT/directorios
         + bootloader y configuración
         + margen de seguridad
```

Además:

- `required <= device_size`.
- Ningún archivo supera `max_file_bytes`.
- La cantidad de clústeres entra en el rango del FS.
- El tamaño de clúster es válido para el FS y el volumen.
- La etiqueta es válida para el FS.
- El volumen FAT16 no supera su máximo.
- La GPT de respaldo entra en el último LBA.
- La partición entra y no se solapa con las tablas.

## 6. Reglas de decisión para la UI

`IPrepController::capabilities(image, config)` devuelve:

```cpp
struct CapabilityReport {
    bool raw = false;
    bool iso_extract = false;
    std::vector<PartitionScheme> schemes;
    std::vector<FirmwareTarget> targets;
    std::vector<FileSystemKind> filesystems;
    std::vector<ValidationIssue> reasons;
};
```

La UI:

- muestra solo modos, esquemas, destinos y FS con `true`;
- muestra el motivo de los que están en `reasons`;
- vuelve a validar al cambiar cualquier opción;
- no permite iniciar si `validate()` devuelve issues;
- no replica esta tabla en C++ de la UI.

## 7. Mensajes de rechazo

| Combinación | Mensaje |
|---|---|
| BIOS + GPT | “BIOS con GPT requiere BIOS Boot Partition y un cargador GRUB; elegí MBR.” |
| ISO sin cargador UEFI | “La ISO no incluye `EFI/BOOT/BOOTX64.EFI` visible en el árbol.” |
| ISO sin cargador BIOS | “La ISO no incluye isolinux/syslinux instalable en FAT; usá escritura en bruto.” |
| ISO UDF-only | “La extracción UDF no está soportada; usá escritura en bruto.” |
| Falta espacio | “Se necesitan X y el destino tiene Y.” |
| Archivo demasiado grande | “El archivo mide X y FAT32/FAT16 admite 4 GiB − 1.” |
| FAT16 no entra | “El volumen no entra en FAT16; elegí FAT32.” |
