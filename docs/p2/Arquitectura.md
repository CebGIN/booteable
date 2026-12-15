# Arquitectura · Parte 2

Estado: **WP8–WP16 entregados** (tag `entrega-p2`). Prueba física pendiente de laboratorio.
Documento relacionado: [`Requerimientos.md`](Requerimientos.md) · [`Matriz-compatibilidad.md`](Matriz-compatibilidad.md).

## 1. Principios

La parte 2 extiende la arquitectura de la parte 1 sin romperla:

1. **Dos mundos separados.** El preparador sigue usando syscalls de Linux; el
   cargador que se copia a la USB se ejecuta después en firmware BIOS o UEFI.
2. **La preparación se construye y se verifica.** Escribir no es preparar: toda
   operación termina con sincronización y relectura.
3. **El dominio decide.** La UI no inspecciona ISOs, no calcula FAT y no abre
   dispositivos. Solo muestra el resultado de `IPrepController`.
4. **Nada de herramientas externas en runtime.** El código implementa la
   inspección, el particionado, el formato, la copia y la verificación.
5. **La compatibilidad se declara.** Una combinación no soportada se rechaza
   antes de abrir el dispositivo, con un motivo concreto.
6. **El modo P1 se conserva.** El camino GPT/FAT32 con `BOOTX64.EFI` propio
   queda como modo `Builtin` y sigue cubierto por las pruebas históricas.
7. **La cancelación no es éxito.** Un medio cancelado o interrumpido queda como
   `Incomplete`, nunca como `Verified`.

## 2. Decisiones de arquitectura

| ADR-P2 | Decisión | Motivo | Consecuencia |
|---|---|---|---|
| 01 | Tres modos: `Builtin`, `Raw`, `IsoExtract` | La parte 1 no debe romperse y la parte 2 necesita dos modos nuevos | `PrepRunner` despacha por modo; la UI muestra solo las opciones aplicables |
| 02 | Inspección separada de construcción | La UI necesita saber qué imagen es antes de planificar | `ImageProbe` + `Iso9660` + `ElTorito` |
| 03 | Plan de medio explícito | Capacidad, archivos y particiones deben validarse antes de escribir | `MediaPlan` calculado por el dominio, no por la UI |
| 04 | Escritores de FS propios | El profesor permite librerías/APIs, pero no delegar en `mkfs.*` | `FatBuilder` con verificación propia |
| 05 | MBR y GPT de una partición | El alcance acortado no necesita varias particiones | `MbrWriter`, `GptWriter` y `PartitionLayout` |
| 06 | SYSLINUX embebido para BIOS | Es la ruta más acotada para MBR + FAT16/FAT32 | Dependencia de build; BIOS + GPT se rechaza |
| 07 | Solo FAT16/FAT32 | La asignación pide mínimo dos FS; exFAT queda fuera | Una sola partición y menos superficie de error |
| 08 | Raw conserva la imagen | Es la ruta correcta para ISOs híbridas y cualquier imagen completa | No se particiona ni formatea; se compara SHA-256 |
| 09 | Sin perfil Windows | La asignación no lo exige; raw genérico sigue disponible | No hay UDF parser, WIM ni bootmgr |
| 10 | Verificación por modo | Los datos y la estructura no son iguales en raw y extracción | `RawImageFlasher` y `MediaVerifier` separados |
| 11 | UI sin lógica de negocio | La TUI no debe replicar la matriz de compatibilidad | `IPrepController::capabilities()` y `validate()` |
| 12 | Sin cambios de seguridad | Se mantienen política, confirmación, identidad y desmontaje | Toda ruta nueva reutiliza `SafetyPolicy` y `MountManager` |

## 3. Vista de componentes

```text
┌──────────────────────── Linux · proceso booteable ─────────────────────────┐
│  ui/ (Guayaba) → IPrepController → app/PrepController                     │
│                                      ├── image/ImageProbe                  │
│                                      ├── iso/Iso9660 · ElTorito            │
│                                      ├── fs/FatBuilder                      │
│                                      ├── partition/MbrWriter · GptWriter    │
│                                      ├── image/MediaImageBuilder            │
│                                      ├── boot/BootProvisioner               │
│                                      ├── device/RawImageFlasher             │
│                                      ├── device/MediaImageFlasher           │
│                                      ├── device/SafetyPolicy                │
│                                      └── device/PosixDeviceWriter           │
│  core/ SHA-256 · CRC32 · Bytes          domain/ tipos y validación          │
└─────────────────────────────────────────────────────────────────────────────┘
             │ escribe medio raw o extraído          ▲ lee identidad y contenido
             ▼                                      │
     /dev/sdX  ── MBR/GPT + FAT16/FAT32 ── cargador BIOS/UEFI
             │
┌──────────────────────── Equipo de prueba · firmware ────────────────────────┐
│  SeaBIOS (BIOS) o UEFI (OVMF/equipo físico) → cargador de la ISO             │
└─────────────────────────────────────────────────────────────────────────────┘
```

Responsabilidades:

| Módulo | Responsabilidad | No hace |
|---|---|---|
| `domain/` | Tipos, enums y validación pura | No lee archivos ni abre dispositivos |
| `core/` | SHA-256, CRC32 y utilidades de bytes | No conoce ISO, FAT ni UI |
| `iso/` | Parseo ISO9660, El Torito y detección UDF | No escribe el medio |
| `fs/` | Formateo y población de FAT16/FAT32 | No decide la UI ni la política |
| `partition/` | MBR/GPT, alineación y tamaños | No copia archivos |
| `image/` | Inspección, construcción y verificación de imágenes | No abre `/dev` |
| `boot/` | Copia e instalación de cargadores | No formatea volúmenes |
| `device/` | Enumeración, montajes, escritura y relectura | No construye el medio |
| `app/` | Orquestación, estado, progreso y cancelación | No dibuja ni usa `ioctl` directamente |
| `ui/` | Lista, opciones, confirmación, progreso y resultado | No calcula geometrías ni hashes |
| `cli/` | Entrada headless | No usa Guayaba |
| `boot/` (EFI) | Programa de arranque propio de P1 | No conoce Linux ni la parte 2 |

## 4. Modelo de dominio

La parte 1 mantiene sus tipos. La parte 2 agrega, de forma aditiva:

```cpp
namespace booteable {

enum class PrepMode { Builtin, Raw, IsoExtract };
enum class FirmwareTarget { Bios, Uefi, Hybrid };
enum class PartitionScheme { Mbr, Gpt };
enum class FileSystemKind { Fat16, Fat32 };

enum class ImageKind {
    Unknown,
    Iso9660,
    IsoHybrid,
    Udf,        // solo detección por firma; no se parsea
    RawGpt,
    RawMbr
};

enum class BootSupport : std::uint32_t {
    None = 0,
    Bios = 1u << 0,
    Uefi = 1u << 1
};

struct FormatOptions {
    std::string volume_label = "BOOTEABLE";
    std::uint32_t cluster_bytes = 0;   // 0 = automático
    bool quick = true;                 // false = formato completo
};

struct ImageInfo {
    std::string path;
    std::uint64_t size_bytes = 0;
    ImageKind kind = ImageKind::Unknown;
    std::uint32_t sector_size = 512;
    std::string volume_label;
    BootSupport boot = BootSupport::None;
    bool hybrid = false;
    bool has_iso9660 = false;
    bool has_joliet = false;
    bool has_rock_ridge = false;
    bool has_udf = false;
    PartitionScheme detected_scheme = PartitionScheme::Mbr;
    std::string efi_loader_path;
    std::string bios_loader_path;
    bool requires_exact_size = false;
    std::vector<std::string> warnings;
};

struct CapacityEstimate {
    std::uint64_t payload_bytes = 0;
    std::uint64_t overhead_bytes = 0;
    std::uint64_t required_bytes = 0;
    std::uint64_t available_bytes = 0;
    std::uint64_t free_after_bytes = 0;
    std::uint64_t max_file_bytes = 0;
    bool ok = false;
    std::string error;
};

struct MediaPartition {
    std::string name;              // boot, esp, bios_boot
    PartitionScheme scheme = PartitionScheme::Gpt;
    FileSystemKind fs = FileSystemKind::Fat32;
    std::uint64_t first_lba = 0;
    std::uint64_t sector_count = 0;
    bool active = false;
    std::uint8_t mbr_type = 0;
    std::string gpt_type;          // GUID canónico
};

struct MediaFile {
    std::string path;              // ruta relativa con '/'
    std::uint64_t size_bytes = 0;
    std::uint64_t source_offset = 0;
    std::string sha256;
};

struct MediaConfig {
    DeviceInfo device;
    std::string image_path;
    PrepMode mode = PrepMode::Builtin;
    PartitionScheme scheme = PartitionScheme::Gpt;
    FirmwareTarget target = FirmwareTarget::Uefi;
    FileSystemKind fs = FileSystemKind::Fat32;
    FormatOptions format;
    bool overwrite_confirmed = false;
};

struct MediaPlan {
    MediaConfig config;
    ImageInfo image;
    std::vector<MediaPartition> partitions;
    std::vector<MediaFile> files;
    CapacityEstimate capacity;
    BootSupport boot;
    std::vector<std::string> warnings;
};

struct PrepProgress {
    PrepStage stage = PrepStage::Idle;
    std::uint64_t bytes_done = 0;
    std::uint64_t bytes_total = 0;
    std::uint64_t files_done = 0;
    std::uint64_t files_total = 0;
    int percent = 0;
    std::string detail;
    bool waiting = false;
};

} // namespace booteable
```

Etapas nuevas de `PrepStage`:

```text
Inspecting → Planning → Validating → Unmounting → Opening
→ Partitioning → Formatting → Copying → ConfiguringBoot
→ Syncing → Verifying → Done
```

`Builtin` conserva las etapas históricas (`Building`, `Writing`, etc.) o las
mapea a las nuevas sin cambiar su resultado visible.

## 5. Contratos

### 5.1 `IPrepController`

Se mantienen los métodos de la parte 1 y se agregan extensiones con
implementación por defecto para no romper `FakePrepController`:

```cpp
class IPrepController {
public:
    virtual ~IPrepController() = default;

    virtual std::vector<DeviceInfo> devices() = 0;
    virtual SafetyReport safety(const DeviceInfo& device) = 0;
    virtual ValidationReport validate(const PrepConfig& config) = 0;
    virtual bool start(const PrepConfig& config) = 0;
    virtual void cancel() = 0;
    virtual PrepProgress progress() const = 0;
    virtual PrepResult result() const = 0;
    virtual bool running() const = 0;

    // Parte 2. La UI pide datos, no los calcula.
    virtual ImageInfo inspect_image(const std::string& path,
                                    std::string& error) {
        (void)path;
        error = "El controlador no inspecciona imágenes.";
        return {};
    }
    virtual std::vector<std::string> image_candidates(
        const std::string& directory) {
        (void)directory;
        return {};
    }
    virtual ValidationReport validate_media(
        const MediaConfig& config, const ImageInfo& image,
        const std::vector<MediaFile>& files = {}) {
        return validate_media_config(config, image, files);
    }
    virtual CapabilityReport capabilities(const ImageInfo& image,
                                          const MediaConfig& config) {
        return booteable::capabilities(image, config);
    }
    virtual CapacityEstimate estimate(const MediaConfig& config,
                                      const ImageInfo& image,
                                      const std::vector<MediaFile>& files = {}) {
        return booteable::estimate(config, image, files);
    }
    virtual bool start_media(const MediaConfig& config) {
        (void)config;
        return false;
    }
};
```

La implementación real usa `start_media` para los modos nuevos. La UI histórica
puede seguir usando `start` para `Builtin`.

### 5.2 `IPrepRunner`

```cpp
class IPrepRunner {
public:
    virtual ~IPrepRunner() = default;

    using WaitBeforeWrite = std::function<bool()>;

    virtual PrepResult run(
        const PrepConfig& config, const std::atomic_bool& cancel,
        const std::function<void(const PrepProgress&)>& progress,
        WaitBeforeWrite wait_before_write = {}) = 0;

    // WP8 lo agrega con implementación por defecto para no romper P1; WP13 lo
    // implementa en PrepRunner con despacho por PrepMode.
    virtual PrepResult run_media(
        const MediaPlan& plan, const std::atomic_bool& cancel,
        const std::function<void(const PrepProgress&)>& progress,
        WaitBeforeWrite wait_before_write = {}) {
        // devuelve BuildError: "El runner no soporta medios de la parte 2."
    }

    virtual ImageBuildResult build_image(const PrepConfig& config,
                                         const std::filesystem::path& output) = 0;
};
```

## 6. Flujo de preparación

### 6.1 Raw

```text
UI → Controller → ImageProbe
                 → validate_raw (tamaño, identidad, seguridad)
                 → Unmounting
                 → Opening
                 → Writing (copia 1 MiB)
                 → Syncing (fsync + BLKFLSBUF)
                 → Verifying (SHA-256 de los bytes copiados)
                 → Done
```

Reglas:

- `image_size <= device_size`.
- Si la imagen tiene GPT, se exige tamaño exacto: una GPT de respaldo fuera del
  último LBA del destino no es válida.
- Si la imagen es ISO/híbrida y el destino es mayor, se copia la imagen y se
  limpia la cola necesaria para no dejar restos de tablas anteriores.
- La verificación compara solo los bytes de la imagen, no todo el dispositivo.
- El progreso se mide sobre `image_size`.

### 6.2 Extracción ISO

```text
UI → Controller → ImageProbe → Iso9660/ElTorito
                 → MediaPlanner (capacidad, archivos, FS, partición)
                 → validate_media (matriz de compatibilidad)
                 → MediaImageBuilder
                     → PartitionLayout/MbrWriter/GptWriter
                     → FatBuilder
                     → Copy files
                     → BootProvisioner
                 → ImageVerifier del archivo construido
                 → Unmounting
                 → Opening
                 → Writing (solo regiones con contenido)
                 → Syncing
                 → MediaVerifier (relectura)
                 → Done
```

La imagen extraída se construye como archivo disperso del tamaño del destino. Se
escriben tablas, metadatos, archivos y GPT de respaldo; los huecos no se reservan
en RAM ni se copian al dispositivo.

### 6.3 Pausa antes de escribir

Se conserva la pausa de la parte 1: después de construir y verificar la imagen
del medio, antes de abrir la USB. La UI muestra el plan final y el usuario pulsa
`[ Continuar y escribir ]`. Cancelar en ese punto no toca el dispositivo.

Implementación de WP13: `PrepRunner::run_media` valida el plan y la política
antes de cualquier apertura; en `IsoExtract` construye y verifica el archivo
disperso con `MediaImageBuilder` y delega la escritura a `MediaImageFlasher`
(comparación por regiones, no el `ImageVerifier` de P1); en `Raw` usa
`RawImageFlasher`. `PrepController::start_media` reutiliza el hilo,
el mutex, `cancel_` y la pausa de `start`. Las etapas nuevas de `PrepStage` se
agregaron al final del enum para conservar los valores históricos; el orden
visible lo fija el mapeo de progreso del runner.

## 7. Inspección de imágenes

### 7.1 `ImageProbe`

Lee solo las regiones necesarias:

1. sectores 0 y 1 para detectar MBR/GPT;
2. sector 16 × 2048 para ISO9660 (`CD001` a 0x8000);
3. descriptor de arranque El Torito;
4. firma UDF (solo advertencia, sin parser);
5. tabla de particiones del MBR para detectar híbridas;
6. tamaño real del archivo y sector lógico declarado.

Salida: `ImageInfo` con tipo, soporte de arranque, cargadores y advertencias.

### 7.2 ISO9660

Soporte:

- Volume Descriptor Set: primario y terminador.
- Supplementary Volume Descriptor (Joliet) para nombres Unicode.
- Rock Ridge: solo `NM` para nombres.
- Registros de directorio y subdirectorios.
- Lectura por extent, sin cargar el archivo completo en memoria.

Prioridad de nombres: **Rock Ridge `NM` > Joliet > ISO9660**. Las rutas se
normalizan a `/`, se rechazan `..`, rutas absolutas, ciclos y duplicados.

No se soportan multi-extent, `CE`, `SL`, `PX` ni `TF`.

### 7.3 El Torito

- Valida la entrada de validación y el checksum.
- Lee la entrada inicial (default) y las entradas de sección.
- Identifica plataforma BIOS (`0x00`) y UEFI (`0xEF`).
- Extrae la imagen de arranque y su tamaño.

No se parsean imágenes FAT de El Torito. El cargador UEFI debe estar visible en
el árbol ISO9660 como `EFI/BOOT/BOOTX64.EFI`; si solo existe dentro de
`efiboot.img`, la extracción se rechaza.

### 7.4 UDF

Solo se detecta la firma UDF para advertir que la extracción no está soportada.
No se interpretan descriptores, particiones ni archivos. En raw la imagen se
puede copiar igual.

## 8. Sistemas de archivos

### 8.1 FAT16/FAT32

`FatBuilder` es genérico y no reemplaza al `Fat32Writer` fijo de P1:

- árbol de archivos y directorios con asignación contigua;
- nombres largos (entradas `0x0F`) con checksum;
- nombres cortos generados y colisiones detectadas;
- UTF-8 a UTF-16 para LFN; se rechazan nombres inválidos o demasiado largos;
- tamaños de clúster configurables;
- formato rápido determinista: fechas fijas, orden alfabético y mismo volumen
  ID para que dos construcciones iguales sean idénticas;
- FAT primaria y de respaldo;
- FSInfo en FAT32;
- verificación de BPB, cadenas, directorios y hashes.

Decisiones de WP10:

- 32 sectores reservados en ambas familias, como P1;
- raíz fija de 512 entradas en FAT16 y raíz encadenada en FAT32;
- el clúster automático es el menor válido y nunca menor que el sector lógico;
- `..` de un directorio de primer nivel apunta a 0, también en FAT32;
- el volumen ID y las fechas son fijos para que dos builds sean idénticos;
- el formato rápido solo escribe metadatos y contenido; el completo pone a cero
  la región de datos;
- `FsVerifier` relee BPB, FSInfo, FAT, directorios, LFN, contenido y SHA-256;
- `fsck.vfat -n` es una comprobación opcional de las fixtures, no parte del
  binario de producción.

Límites:

- FAT32: mínimo 65 525 clústeres; archivo máximo 4 GiB − 1.
- FAT32 no puede pasar de `0xFFFFFFFF × sector`: ~2 TiB con 512 B y ~16 TiB
  con 4096 B, aunque la cantidad de clústeres permita más.
- El clúster no puede ser menor que el sector lógico; la elección automática
  arranca en `max(512 B, sector)` y prueba potencias de dos.
- FAT16: volumen máximo dependiente del clúster (hasta 4 GiB con 64 KiB);
  archivo máximo 4 GiB − 1.
- La FAT se escribe por tramos; no se reserva el volumen completo en RAM.

## 9. Particiones

`PartitionLayout` calcula una sola partición con inicio en la primera frontera
de 1 MiB que no pise las tablas. Para GPT reserva LBA 0 (MBR protector), LBA 1
(cabecera primaria), LBA 2..2+N-1 (entradas primarias) y el final del disco para
las entradas y la cabecera de respaldo. Rechaza BIOS + GPT, destino híbrido y
GPT con FAT16.

```cpp
PartitionLayoutResult compute_partition_layout(const PartitionLayoutSpec&);
bool partition_layout_has_overlaps(const PartitionLayout&);
```

### 9.1 MBR

- Tabla de 4 entradas primarias;
- una partición activa para BIOS;
- tipos `0x0C` (FAT32 LBA) y `0x0E` (FAT16 LBA);
- CHS calculado o saturado para discos grandes;
- firma `0x55AA`;
- código de arranque opcional; WP12 escribe el `mbr.bin` de SYSLINUX y deja la
  partición activa.

### 9.2 GPT

Se generaliza `GptWriter`:

- MBR protector con una entrada `0xEE`;
- cabecera y entradas primarias;
- cabecera y entradas de respaldo, con la cabecera en el último LBA;
- entrada ESP (`C12A7328-F81F-11D2-BA4B-00A0C93EC93B`);
- una sola entrada de partición (ESP); no hay partición de datos en este
  alcance;
- BIOS Boot Partition
  (`21686148-6449-6E6F-744E-656564454649`) solo si en el futuro se implementa
  BIOS + GPT con GRUB;
- alineación de 1 MiB;
- CRC de cabecera y entradas.

En esta entrega BIOS + GPT se rechaza.

## 10. Arranque

El planificador vive en `src/boot/` y devuelve un `BootPlan` (`BootFile` +
`BootPatch`) que `MediaImageBuilder` aplica sobre la partición ya planificada.
`SyslinuxBoot` no se apoya en una instalación de SYSLINUX en el equipo: usa los
binarios de `assets/syslinux/`, que `tools/embed-bootloaders.py` convierte en
`EmbeddedSyslinux.{hpp,cpp}` durante la compilación.

### 10.1 UEFI

`plan_uefi_boot`:

1. Localiza `EFI/BOOT/BOOTX64.EFI` en el árbol de la ISO (o la ruta forzada).
2. Comprueba la firma `MZ` del cargador antes de planificar.
3. Copia el árbol `EFI/` y asegura la ruta canónica `EFI/BOOT/BOOTX64.EFI`.
4. Deja que `MediaVerifier` compruebe el contenido y el SHA-256 en la relectura.

UEFI puede arrancar desde GPT o MBR, siempre que el volumen sea FAT. En MBR la
partición usa el tipo FAT LBA (`0x0C`/`0x0E`); OVMF la enumera y aplica la ruta
de arranque extraíble.

### 10.2 BIOS con SYSLINUX

`plan_syslinux_boot`:

1. Requiere MBR y destino BIOS; BIOS + GPT se rechaza.
2. Localiza `isolinux.cfg` (o `syslinux.cfg`) y lo adapta a `syslinux.cfg`,
   quitando los prefijos `/isolinux/` y `/syslinux/`.
3. Copia los módulos del directorio de arranque, `ldlinux.c32` y `memdisk`.
4. Agrega la plantilla de `ldlinux.sys` en memoria.

`build_media_image` completa la instalación:

1. Planifica la FAT y obtiene el primer sector de `ldlinux.sys`.
2. Reubica la plantilla: escribe el mapa de extensiones contiguas, los dos
   sectores ADV y el checksum que SYSLINUX valida al arrancar.
3. Escribe el volumen y, después, fusiona `ldlinux.bss` sobre el BPB, con el
   salto `EB 58 90`, OEM `SYSLINUX`, los punteros al primer sector y `0x55AA`.
4. Escribe el MBR con `mbr.bin` y la partición activa.
5. `verify_syslinux_install` relee la imagen y exige firma del MBR, partición
   activa, firma y código del boot sector, y puntero correcto a `ldlinux.sys`.

Los binarios de SYSLINUX se incorporan en build; no se invoca `syslinux` en
runtime.

### 10.3 Raw genérico

No hay un provisionador Windows:

- raw copia cualquier imagen completa;
- el firmware usa el MBR/El Torito que ya trae la imagen;
- si la imagen no se reconoce, se advierte pero se permite continuar;
- no se copian `bootmgr`, WIM ni archivos de arranque Windows;
- UDF solo se detecta por firma.

## 11. Verificación

### 11.1 Raw

- Hash SHA-256 de la imagen calculado al leerla.
- Relectura de los mismos bytes desde el dispositivo.
- Comparación por bloques.
- Si el destino es mayor, se verifica además que la cola escrita quedó limpia.
- Un byte alterado produce `VerificationFailed`.

### 11.2 Medio extraído

`MediaVerifier` comprueba:

1. MBR/GPT, firmas, CRC y coherencia entre GPT primaria y de respaldo;
2. BPB de FAT y FSInfo;
3. FAT y cadenas de clústeres;
4. árbol de directorios y nombres largos;
5. contenido y SHA-256 de cada archivo copiado;
6. archivos de arranque y configuración: `EFI/BOOT/BOOTX64.EFI` o
   `ldlinux.sys`, `ldlinux.c32`, `memdisk` y `syslinux.cfg`;
7. MBR con código de SYSLINUX y partición activa, y boot sector con la firma y
   el puntero al primer sector de `ldlinux.sys`;
8. manifiesto del medio y hash canónico.

```cpp
MediaBuildResult build_media_image(const MediaBuildRequest&);
class MediaVerifier {
    bool verify(const std::filesystem::path&, const std::vector<MediaFile>&,
                const std::string& label, ImageManifest&, std::string&) const;
    bool verify_against(const std::filesystem::path&,
                        const std::vector<MediaFile>&,
                        const std::string& label, const ImageManifest&,
                        ImageManifest&, std::string&) const;
};
```

`MediaImageBuilder` crea el archivo disperso, escribe tablas y FAT, sincroniza,
cierra y llama a `MediaVerifier::verify` sobre la relectura. Si la verificación
falla, borra la imagen y devuelve un error en español. El manifiesto cubre MBR,
GPT primaria, la partición completa y el tramo de respaldo (entradas +
cabecera).

La verificación de estructura no reemplaza la prueba de arranque; QEMU y la
prueba física son evidencias separadas.

## 12. UI

Tres pantallas:

```text
1 Selección → 2 Confirmación → 3 Progreso/Resultado
```

- **Selección**: lista de USB, navegador de fuentes (carpetas + `.iso`/`.img`),
  ruta manual, modo, esquema, destino, FS, etiqueta, clúster y
  rápido/completo. La primera fila de la fuente es la **imagen integrada
  BOOTEABLE**; las opciones incompatibles se muestran deshabilitadas con su
  motivo.
- **Confirmación**: resumen completo, capacidad y advertencia.
- **Progreso/Resultado**: etapas reales, progreso, cancelación y resultado.

La entrada es una sola TUI: `MediaApp` compone el shell y el rail de la parte 1
con las tres pantallas de la parte 2. El navegador usa el contrato
`browse_images` del controlador; la UI no recorre el sistema de archivos. Al
elegir una ISO se autodetecta *Extraer ISO*; una imagen GPT/MBR usa *Copiar en
bruto*. Las opciones se implementan como filas navegables con `↑/↓` y `←/→`,
usando `ListView`, `Label` y `Button` existentes. La estructura vive en
`assets/ui/*.gscene`; el comportamiento sigue en C++.

El wizard de seis pasos de la parte 1 conserva su implementación
(`AppScene`, `MainScene`, `StepScene`, `ResultScene`, `ConfirmScene`) y sus
suites `ui_flow`/`ui_scene` como regresión, pero ya no es la entrada. El rail se
comparte mediante `IRailHost`; la exportación `F8` solo está habilitada cuando
la fuente es la imagen integrada.

## 13. Errores

| Situación | Resultado | Mensaje |
|---|---|---|
| Imagen no reconocida | `InvalidImage` | “No se reconoce el formato de la imagen.” |
| Imagen no compatible con el modo | `IncompatibleConfig` | Motivo de la matriz |
| Falta cargador BIOS/UEFI | `IncompatibleConfig` | “La ISO no incluye un cargador BIOS/UEFI compatible.” |
| Falta espacio | `InsufficientSpace` | Requerido y disponible |
| Archivo > límite FS | `FileTooLarge` | Ruta, tamaño y límite |
| Falta SYSLINUX en build | `BootError` | “El binario no se compiló con SYSLINUX.” |
| Falla el cargador | `BootError` | Etapa y detalle |
| SHA-256 distinto | `VerificationFailed` | “La relectura no coincide.” |
| Cancelación | `Cancelled` / `Incomplete` | “La USB puede quedar incompleta.” |
| Desconexión | `Disconnected` | “La USB se desconectó.” |

## 14. Estructura de archivos

```text
src/
  domain/      Types.hpp · Validation.hpp/.cpp (extensiones P2)
  core/        Sha256 · Crc32 · Bytes
  iso/         Iso9660 · ElTorito
  fs/          FileTree · FatBuilder · FsVerifier
  partition/   PartitionLayout · MbrWriter · GptWriter
  image/       ImageProbe · MediaImageBuilder · MediaVerifier
  boot/        BootProvisioner · UefiBoot · SyslinuxBoot
  device/      RawImageFlasher + módulos P1
  app/         MediaPlanner · PrepRunner P2 · PrepController P2
  ui/          MediaApp · MediaSelectionScene · MediaConfirmScene ·
               MediaProgressScene · RailScene + wizard histórico P1
  cli/         inspect · media · prepare + comandos P1
assets/ui/     booteable_media_*.gscene (pantallas P2) · booteable.gscene
               (shell) · booteable_rail.gscene · escenas del wizard P1
tools/         embed-bootloaders.py · make-test-iso.py · run-qemu.sh
docs/p2/       esta documentación
```

## 15. Reglas de dependencia

- `domain/` no incluye Linux, UEFI, Guayaba ni ISO.
- `iso/`, `fs/`, `partition/`, `image/` no incluyen Guayaba.
- `boot/` no incluye UI ni Linux headers.
- `device/` puede incluir Linux; no incluye UI.
- `app/` orquesta; no dibuja.
- `ui/` solo incluye `app/` y `domain/`.
- `cli/` compone las mismas piezas sin UI.
- Los scripts de `tools/` no se invocan desde el binario en runtime.

## 16. Seguridad

- Se reutiliza `SafetyPolicy` y la doble comprobación de identidad.
- Solo USB extraíble, con serie y `by-id`, sin holds y sin `/` ni `/boot`.
- Se desmontan las particiones antes de abrir con `O_EXCL`.
- La confirmación muestra el plan completo y exige casilla + acción explícita.
- Un fallo, cancelación o desconexión deja el medio como incompleto.
- No se firma ni se modifica Secure Boot.
- No se escribe en discos internos ni se permite forzar un destino rechazado.

## 17. Cierre de la entrega (WP16)

- `main` integra WP12, WP13, WP14 y WP15; la rama de WP15 se incorporó con sus
  conflictos de documentación resueltos y sus suites registradas en CTest.
- La detección de arranque BIOS considera visible tanto `isolinux.bin` como
  `isolinux.cfg`/`syslinux.cfg`: el cargador real viaja incrustado y se instala
  en el medio, así que validación, capacidades y planificación usan el mismo
  criterio.
- `UiFormat` traduce las etapas de WP13 (`Inspecting`, `Planning`,
  `Partitioning`, `Formatting`, `Copying`, `ConfiguringBoot`) para el wizard
  histórico y la UI simple; ninguna etapa queda como "Desconocido".
- La verificación final se ejecuta sin hardware: 46 suites, incluidos los
  arranques UEFI/BIOS en QEMU. La prueba física se programa en laboratorio
  después de esa corrida y no se declara realizada.
- El tag anotado `entrega-p2` marca el estado documentado de la entrega.

