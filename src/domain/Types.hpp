#ifndef BOOTEABLE_DOMAIN_TYPES_HPP
#define BOOTEABLE_DOMAIN_TYPES_HPP

#include <cstdint>
#include <string>
#include <vector>

namespace booteable {

// Tamaños y límites compartidos por el dominio, la imagen y la UI. Son
// constantes de formato: no dependen de Linux ni de UEFI.
constexpr std::uint32_t kMinLogicalSector = 512;
constexpr std::uint32_t kMaxLogicalSector = 4096;
constexpr std::uint64_t kMib = 1024ull * 1024ull;
constexpr std::uint64_t kMinEspBytes512 = 48ull * kMib;
constexpr std::uint64_t kMinEspBytes4Kn = 260ull * kMib;
constexpr std::uint64_t kDefaultEspBytes512 = 64ull * kMib;
constexpr std::uint64_t kDefaultEspBytes4Kn = 260ull * kMib;
constexpr std::uint64_t kMaxEspBytes = 2048ull * kMib;
constexpr std::uint32_t kMaxVolumeLabelLength = 11;

// Límites de FAT compartidos por la validación de la parte 2. FAT16 y FAT32
// comparten el máximo de archivo; el volumen y el clúster cambian por familia.
// FAT32 exige 65 525 clústeres como mínimo; FAT16 solo llega a 65 524.
constexpr std::uint64_t kFatMaxFileBytes = 0xFFFFFFFFull;   // 4 GiB − 1
constexpr std::uint64_t kFat16MinClusters = 4085;
constexpr std::uint64_t kFat16MaxClusters = 65524;
constexpr std::uint64_t kFat32MinClusters = 65525;
constexpr std::uint64_t kFat32MaxClusters = 0x0FFFFFF5ull;  // límite de FAT32
constexpr std::uint32_t kMinClusterBytes = 512;
constexpr std::uint32_t kMaxClusterBytes = 65536;

// Alineación de la partición y reserva para las tablas GPT de respaldo. El
// estimador de capacidad y el constructor del medio deben usar el mismo valor.
constexpr std::uint64_t kMediaAlignmentBytes = kMib;

// La parte 1 solo usaba UEFI/GPT/FAT32. Los enumeradores nuevos se agregan al
// final para que los valores históricos no cambien (Uefi = 0, Gpt = 0,
// Fat32 = 0). El comportamiento de P1 no depende del valor numérico, pero
// mantenerlo evita sorpresas en serializaciones y en pruebas de compatibilidad.
enum class PrepMode { Builtin, Raw, IsoExtract };
enum class FirmwareTarget { Uefi = 0, Bios = 1, Hybrid = 2 };
enum class PartitionScheme { Gpt = 0, Mbr = 1 };
enum class FileSystemKind { Fat32 = 0, Fat16 = 1 };

static_assert(static_cast<int>(FirmwareTarget::Uefi) == 0,
              "FirmwareTarget::Uefi conserva el valor histórico de P1");
static_assert(static_cast<int>(PartitionScheme::Gpt) == 0,
              "PartitionScheme::Gpt conserva el valor histórico de P1");
static_assert(static_cast<int>(FileSystemKind::Fat32) == 0,
              "FileSystemKind::Fat32 conserva el valor histórico de P1");

enum class ImageKind {
    Unknown,
    Iso9660,
    IsoHybrid,
    Udf,        // solo detección por firma; no se parsea
    RawGpt,
    RawMbr
};

// Máscara de soporte de arranque. `Hybrid` en FirmwareTarget significa que la
// imagen declara ambos, no que el medio vaya a instalar los dos cargadores.
enum class BootSupport : std::uint32_t {
    None = 0,
    Bios = 1u << 0,
    Uefi = 1u << 1
};

constexpr BootSupport operator|(BootSupport left, BootSupport right) {
    return static_cast<BootSupport>(static_cast<std::uint32_t>(left) |
                                    static_cast<std::uint32_t>(right));
}

constexpr BootSupport operator&(BootSupport left, BootSupport right) {
    return static_cast<BootSupport>(static_cast<std::uint32_t>(left) &
                                    static_cast<std::uint32_t>(right));
}

constexpr BootSupport operator|=(BootSupport& left, BootSupport right) {
    left = left | right;
    return left;
}

constexpr bool has_boot(BootSupport value, BootSupport flag) {
    return static_cast<std::uint32_t>(value & flag) != 0;
}

enum class DeviceTransport { Usb, Sata, Nvme, Mmc, Virtual, Unknown };

enum class PrepStage {
    Idle,
    Enumerating,
    Validating,
    Confirming,
    Building,
    Unmounting,
    Opening,
    Writing,
    Syncing,
    Verifying,
    Done,
    Failed,
    Cancelled,
    Incomplete,
    // WP13. Se agregan al final para no cambiar los valores históricos. Su
    // orden visual lo define el mapeo de progreso, no el valor del enum.
    Inspecting,
    Planning,
    Partitioning,
    Formatting,
    Copying,
    ConfiguringBoot
};

enum class PrepOutcome {
    None,
    Verified,
    VerificationFailed,
    Cancelled,
    Incomplete,
    PermissionDenied,
    InvalidTarget,
    Disconnected,
    InsufficientSpace,
    BuildError,
    DeviceError,
    UnmountError
};

enum class SafetyVerdict { Allowed, AllowedWithWarning, Rejected };

// Geometría con la que se exporta una imagen de arranque. `Standard` produce
// una imagen de 64 MiB y sector 512 independiente de cualquier USB; `Selected`
// replica el tamaño y el sector del dispositivo elegido para poder flashearla
// 1:1.
enum class ExportGeometry { Standard, Selected };

struct DevicePartition {
    std::string name;          // sdb1
    std::string mount_point;   // vacío si no está montada
    std::uint64_t size_bytes = 0;
    std::string dev_id;        // major:minor de sysfs, para mountinfo
};

struct DeviceInfo {
    std::string path;          // /dev/sdb
    std::string by_id;         // /dev/disk/by-id/usb-...
    std::string model;
    std::string serial;
    std::uint64_t size_bytes = 0;
    std::uint32_t logical_sector = 512;
    bool removable = false;
    DeviceTransport transport = DeviceTransport::Unknown;
    bool read_only = false;
    std::vector<DevicePartition> partitions;
    std::string dev_id;                 // major:minor del disco
    std::vector<std::string> holders;   // dm/md/LVM que retienen el disco
};

struct SystemContext {
    std::string root_device;       // sda
    std::string boot_device;       // puede ser igual a root_device
    std::vector<std::string> mounted_device_names;
};

struct SafetyReport {
    SafetyVerdict verdict = SafetyVerdict::Rejected;
    std::vector<std::string> reasons;
    std::vector<std::string> warnings;
};

struct BootImageSpec {
    std::uint64_t disk_bytes = 0;                 // tamaño exacto del destino
    std::uint64_t esp_bytes = 0;                  // 0 = automático según sector
    std::string volume_label = "BOOTEABLE";
    std::uint32_t logical_sector = 512;
};

struct ImageLayout {
    std::uint32_t sector_size = 512;
    std::uint64_t total_sectors = 0;
    std::uint64_t esp_first_lba = 2048;
    std::uint64_t esp_sectors = 0;
    std::uint64_t backup_header_lba = 0;
    std::uint64_t backup_entries_lba = 0;
    std::uint64_t first_usable_lba = 0;
    std::uint64_t last_usable_lba = 0;
    std::uint32_t entry_sectors = 32;
    std::uint32_t fat_sectors = 0;
    std::uint32_t cluster_count = 0;
    std::string efi_path = "EFI/BOOT/BOOTX64.EFI";
};

struct ValidationIssue {
    std::string field;
    std::string message;
};

struct ValidationReport {
    std::vector<ValidationIssue> issues;
    bool ok() const { return issues.empty(); }
};

// --- Modelo de la parte 2 -------------------------------------------------------
// La parte 1 conserva PrepConfig y sus tipos. Estos tipos describen una imagen
// inspeccionada, una configuración de medio y el plan calculado por el dominio.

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

// Entrada de un directorio de imágenes para el navegador de la UI. El contrato
// la entrega ya filtrada y ordenada; la UI solo pinta y navega.
struct DirectoryEntry {
    std::string name;          // nombre visible, sin el prefijo del directorio
    std::string path;          // ruta completa
    bool is_directory = false;
    std::uint64_t size_bytes = 0;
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
    BootSupport boot = BootSupport::None;
    std::vector<std::string> warnings;
};

// Respuesta de `capabilities`: la UI solo ofrece lo que aparece en estas listas.
// Los motivos explican por qué una opción esperada no está disponible.
struct CapabilityReport {
    bool builtin = false;
    bool raw = false;
    bool iso_extract = false;
    std::vector<PartitionScheme> schemes;
    std::vector<FirmwareTarget> targets;
    std::vector<FileSystemKind> filesystems;
    std::vector<ValidationIssue> reasons;
};

struct ImageRegion {
    std::uint64_t offset = 0;
    std::uint64_t length = 0;
    std::string sha256;         // hash del contenido de la región
};

struct ImageManifest {
    std::uint64_t disk_bytes = 0;
    std::vector<ImageRegion> regions;   // MBR, GPT, ESP, GPT de respaldo
    std::string manifest_sha256;        // hash de la lista canónica
};

struct PrepConfig {
    DeviceInfo device;
    std::string image_path;     // vacío = archivo temporal disperso
    std::uint64_t esp_bytes = 0;                    // 0 = automático
    std::string volume_label = "BOOTEABLE";         // configurable
    bool overwrite_confirmed = false;               // casilla + Enter
};

struct PrepProgress {
    PrepStage stage = PrepStage::Idle;
    std::uint64_t bytes_done = 0;
    std::uint64_t bytes_total = 0;
    int percent = 0;
    std::string detail;
    // Pausa real después de construir/verificar la imagen y antes de abrir la
    // USB. La UI la usa para mostrar "Imagen lista" y esperar Confirmar.
    bool waiting = false;
};

struct PrepResult {
    PrepOutcome outcome = PrepOutcome::None;
    PrepStage failed_stage = PrepStage::Idle;
    std::string message;
    std::string image_sha256;   // hash del manifiesto de la imagen
    std::string device_sha256;  // hash del manifiesto releído del dispositivo
    std::uint64_t bytes_written = 0;
    bool synchronized = false;
    bool verified = false;
};

} // namespace booteable

#endif // BOOTEABLE_DOMAIN_TYPES_HPP
