#include "domain/Validation.hpp"

#include <algorithm>
#include <cstdint>
#include <string>

namespace booteable {
namespace {

constexpr std::uint64_t kAlignmentBytes = kMib;      // ESP/partición alineada a 1 MiB
constexpr std::uint64_t kGptEntriesBytes = 128ull * 128ull;
constexpr std::uint64_t kFatMetadataReserve = 1ull * kMib;
constexpr std::uint64_t kFileEntryBytes = 512;
constexpr std::uint64_t kFat32MaxClusters = 0x0FFFFFF5ull;

constexpr const char* kBiosGptMessage =
    "BIOS con GPT requiere BIOS Boot Partition y un cargador GRUB; elegí MBR.";
constexpr const char* kNoUefiMessage =
    "La ISO no incluye `EFI/BOOT/BOOTX64.EFI` visible en el árbol.";
constexpr const char* kNoBiosMessage =
    "La ISO no incluye isolinux/syslinux instalable en FAT; usá escritura en "
    "bruto.";
constexpr const char* kUdfMessage =
    "La extracción UDF no está soportada; usá escritura en bruto.";
constexpr const char* kNoIsoMessage =
    "La imagen no contiene un sistema ISO9660 extraíble.";
constexpr const char* kExactGptMessage =
    "La imagen GPT exige un destino del mismo tamaño.";
constexpr const char* kFat16TooLargeMessage =
    "El volumen no entra en FAT16; elegí FAT32.";
constexpr const char* kClusterMessage =
    "El clúster debe ser una potencia de dos entre 512 B y 64 KiB.";

bool is_printable_ascii(char character) {
    const unsigned char value = static_cast<unsigned char>(character);
    return value >= 0x20 && value <= 0x7E;
}

bool is_fat_forbidden(char character) {
    switch (character) {
    case '"':
    case '*':
    case '/':
    case ':':
    case '<':
    case '>':
    case '?':
    case '\\':
    case '|':
        return true;
    default:
        return false;
    }
}

void add_issue(ValidationReport& report, const char* field,
               const std::string& message) {
    report.issues.push_back(ValidationIssue{field, message});
}

void validate_volume_label(const std::string& label, ValidationReport& report,
                           const char* field) {
    if (label.empty() || label.size() > kMaxVolumeLabelLength) {
        add_issue(report, field, "La etiqueta debe tener entre 1 y 11 caracteres.");
        return;
    }

    if (label.front() == ' ') {
        add_issue(report, field, "La etiqueta no puede empezar con un espacio.");
    }
    for (char character : label) {
        if (!is_printable_ascii(character)) {
            add_issue(report, field, "La etiqueta solo admite ASCII imprimible.");
            break;
        }
        if (character >= 'a' && character <= 'z') {
            add_issue(report, field, "La etiqueta debe usar mayúsculas.");
            break;
        }
        if (is_fat_forbidden(character)) {
            add_issue(report, field,
                      "La etiqueta contiene un carácter no válido en FAT.");
            break;
        }
    }
}

std::uint64_t round_up(std::uint64_t value, std::uint64_t alignment) {
    if (alignment == 0) {
        return value;
    }
    return ((value + alignment - 1) / alignment) * alignment;
}

std::string bytes_text(std::uint64_t bytes) {
    if (bytes == 0) {
        return "0 B";
    }
    if (bytes < 1024) {
        return std::to_string(bytes) + " B";
    }
    if (bytes % kMib == 0) {
        return std::to_string(bytes / kMib) + " MiB";
    }
    if (bytes >= kMib) {
        return std::to_string((bytes + kMib - 1) / kMib) + " MiB";
    }
    if (bytes % 1024 == 0) {
        return std::to_string(bytes / 1024) + " KiB";
    }
    return std::to_string(bytes) + " B";
}

std::uint64_t min_volume_bytes(FileSystemKind fs) {
    return fs == FileSystemKind::Fat16 ? kFat16MinClusters * kMinClusterBytes
                                       : kFat32MinClusters * kMinClusterBytes;
}

std::uint32_t choose_cluster_size(FileSystemKind fs,
                                  std::uint64_t volume_bytes) {
    for (std::uint32_t cluster = kMinClusterBytes;
         cluster <= kMaxClusterBytes; cluster <<= 1) {
        const std::uint64_t clusters = volume_bytes / cluster;
        if (fs == FileSystemKind::Fat16) {
            if (clusters >= kFat16MinClusters && clusters <= kFat16MaxClusters) {
                return cluster;
            }
        } else if (clusters >= kFat32MinClusters &&
                   clusters <= kFat32MaxClusters) {
            return cluster;
        }
    }
    return 0;
}

struct FatGeometry {
    std::uint32_t cluster_bytes = 0;
    std::uint64_t volume_bytes = 0;
};

// Aproxima el volumen FAT necesario: datos, dos tablas y una reserva para
// metadatos/directorios. El objetivo es rechazar planes imposibles antes de
// construir; el constructor definitivo recalcula con su propia geometría.
bool fit_fat(FileSystemKind fs, std::uint64_t payload, std::size_t file_count,
             std::uint32_t requested_cluster, FatGeometry& geometry,
             std::string& error) {
    const std::uint64_t minimum = min_volume_bytes(fs);
    const std::uint64_t entry_bytes =
        static_cast<std::uint64_t>(file_count) * kFileEntryBytes;
    std::uint64_t volume =
        std::max(payload + kFatMetadataReserve + entry_bytes, minimum);
    std::uint32_t cluster = requested_cluster;

    for (int iteration = 0; iteration < 4; ++iteration) {
        if (cluster == 0) {
            cluster = choose_cluster_size(fs, volume);
            if (cluster == 0) {
                error = fs == FileSystemKind::Fat16 ? kFat16TooLargeMessage
                                                    : "El volumen no entra en FAT32.";
                return false;
            }
        }

        const std::uint64_t data_bytes = payload + entry_bytes;
        const std::uint64_t data_clusters =
            (data_bytes + cluster - 1) / cluster;
        const std::uint64_t fat_entries = data_clusters + 16;
        const std::uint64_t fat_bytes =
            fat_entries * (fs == FileSystemKind::Fat16 ? 2ull : 4ull);
        const std::uint64_t overhead = kFatMetadataReserve + 2ull * fat_bytes;
        std::uint64_t candidate = std::max(payload + overhead, minimum);
        candidate = round_up(candidate, cluster);

        if (candidate == volume) {
            break;
        }
        volume = candidate;
    }

    const std::uint64_t clusters = volume / cluster;
    if (fs == FileSystemKind::Fat16) {
        if (clusters < kFat16MinClusters || clusters > kFat16MaxClusters) {
            error = requested_cluster != 0
                        ? "El clúster elegido no entra en FAT16."
                        : kFat16TooLargeMessage;
            return false;
        }
    } else if (clusters < kFat32MinClusters || clusters > kFat32MaxClusters) {
        error = requested_cluster != 0
                    ? "El clúster elegido no entra en FAT32."
                    : "El volumen no entra en FAT32.";
        return false;
    }

    geometry.cluster_bytes = cluster;
    geometry.volume_bytes = volume;
    return true;
}

bool is_iso_image(const ImageInfo& image) {
    return image.has_iso9660 || image.kind == ImageKind::Iso9660 ||
           image.kind == ImageKind::IsoHybrid;
}

} // namespace

bool is_supported_sector(std::uint32_t logical_sector) {
    return logical_sector == 512 || logical_sector == 4096;
}

std::uint64_t min_esp_bytes(std::uint32_t logical_sector) {
    return logical_sector == 4096 ? kMinEspBytes4Kn : kMinEspBytes512;
}

std::uint64_t default_esp_bytes(std::uint32_t logical_sector) {
    return logical_sector == 4096 ? kDefaultEspBytes4Kn : kDefaultEspBytes512;
}

std::uint64_t effective_esp_bytes(const PrepConfig& config) {
    if (config.esp_bytes != 0) {
        return config.esp_bytes;
    }
    return default_esp_bytes(config.device.logical_sector);
}

ValidationReport validate_config(const PrepConfig& config) {
    ValidationReport report;
    const DeviceInfo& device = config.device;

    if (!is_supported_sector(device.logical_sector)) {
        add_issue(report, "logical_sector",
                  "El sector lógico debe ser de 512 o 4096 bytes.");
    }

    if (device.size_bytes == 0) {
        add_issue(report, "device.size_bytes",
                  "El dispositivo no reporta capacidad.");
    } else if (is_supported_sector(device.logical_sector) &&
               device.size_bytes % device.logical_sector != 0) {
        add_issue(report, "device.size_bytes",
                  "La capacidad no es múltiplo del sector lógico.");
    }

    const bool automatic_esp = config.esp_bytes == 0;
    const std::uint64_t esp_bytes = effective_esp_bytes(config);
    const std::uint64_t minimum = min_esp_bytes(device.logical_sector);
    if (esp_bytes < minimum) {
        add_issue(report, "esp_bytes",
                  "La ESP debe tener al menos " + std::to_string(minimum / kMib) +
                      " MiB para ese sector lógico.");
    }
    if (esp_bytes > kMaxEspBytes) {
        add_issue(report, "esp_bytes",
                  "La ESP no puede superar los 2048 MiB.");
    }
    if (is_supported_sector(device.logical_sector) &&
        esp_bytes % device.logical_sector != 0) {
        add_issue(report, "esp_bytes",
                  "La ESP debe ser múltiplo del sector lógico.");
    }

    validate_volume_label(config.volume_label, report, "volume_label");

    if (!config.overwrite_confirmed) {
        add_issue(report, "overwrite_confirmed",
                  "Falta la casilla de confirmación de sobrescritura.");
    }

    // Geometría: GPT primaria, ESP alineada y GPT de respaldo. Se replica el
    // cálculo de ImageLayout para rechazar configuraciones imposibles antes de
    // construir o abrir el dispositivo.
    if (is_supported_sector(device.logical_sector) && device.size_bytes != 0 &&
        device.size_bytes % device.logical_sector == 0) {
        const std::uint64_t sector = device.logical_sector;
        const std::uint64_t total_sectors = device.size_bytes / sector;
        const std::uint64_t entry_sectors =
            (kGptEntriesBytes + sector - 1) / sector;
        const std::uint64_t esp_first_lba = kAlignmentBytes / sector;
        const std::uint64_t esp_sectors = esp_bytes / sector;
        const std::uint64_t first_usable = 2 + entry_sectors;

        if (total_sectors <= 2 + 2 * entry_sectors) {
            add_issue(report, "device.size_bytes",
                      "El dispositivo es demasiado pequeño para la GPT.");
        } else {
            const std::uint64_t last_usable = total_sectors - 2 - entry_sectors;
            if (esp_first_lba < first_usable) {
                add_issue(report, "esp_first_lba",
                          "La ESP no puede empezar antes de la GPT primaria.");
            } else if (esp_first_lba > last_usable) {
                add_issue(report, "device.size_bytes",
                          "El dispositivo es demasiado pequeño para la ESP.");
            } else if (esp_first_lba + esp_sectors - 1 > last_usable) {
                // Igual que ImageLayout: una ESP automática se reduce al mayor
                // tamaño que quepa; una ESP explícita que no entra es error.
                if (!automatic_esp) {
                    add_issue(report, "esp_bytes",
                              "La ESP no entra antes de la GPT de respaldo.");
                } else {
                    const std::uint64_t maximum_sectors =
                        last_usable - esp_first_lba + 1;
                    if (maximum_sectors * sector < minimum) {
                        add_issue(report, "esp_bytes",
                                  "La imagen no tiene espacio para una ESP mínima.");
                    }
                }
            }
        }
    }

    return report;
}

ValidationReport validate_efi_size(const PrepConfig& config,
                                   std::uint64_t efi_bytes) {
    ValidationReport report;
    if (efi_bytes == 0) {
        add_issue(report, "boot_efi",
                  "El binario EFI incrustado está vacío.");
        return report;
    }
    const std::uint64_t esp_bytes = effective_esp_bytes(config);
    if (efi_bytes >= esp_bytes) {
        add_issue(report, "boot_efi",
                  "El binario EFI no entra en la ESP.");
    }
    return report;
}

ValidationReport validate(const PrepConfig& config, std::uint64_t efi_bytes) {
    ValidationReport report = validate_config(config);
    const ValidationReport efi = validate_efi_size(config, efi_bytes);
    report.issues.insert(report.issues.end(), efi.issues.begin(), efi.issues.end());
    return report;
}

bool is_supported_cluster_size(std::uint32_t cluster_bytes) {
    if (cluster_bytes < kMinClusterBytes || cluster_bytes > kMaxClusterBytes) {
        return false;
    }
    return (cluster_bytes & (cluster_bytes - 1)) == 0;
}

CapacityEstimate estimate(const MediaConfig& config, const ImageInfo& image,
                          const std::vector<MediaFile>& files) {
    CapacityEstimate result;
    result.available_bytes = config.device.size_bytes;

    std::uint64_t payload = 0;
    if (!files.empty()) {
        for (const MediaFile& file : files) {
            if (file.size_bytes > kFatMaxFileBytes) {
                result.payload_bytes = payload;
                result.required_bytes = payload;
                result.max_file_bytes = kFatMaxFileBytes;
                result.error = "El archivo '" + file.path + "' mide " +
                               bytes_text(file.size_bytes) +
                               " y FAT32/FAT16 admite 4 GiB − 1.";
                return result;
            }
            payload += file.size_bytes;
        }
    } else {
        payload = image.size_bytes;
    }
    result.payload_bytes = payload;

    if (config.mode == PrepMode::Raw) {
        // Raw no formatea ni elige FS: el límite de archivo no aplica y el
        // espacio requerido es exactamente la imagen.
        result.max_file_bytes = 0;
        result.overhead_bytes = 0;
        result.required_bytes = payload;
        result.free_after_bytes =
            payload < result.available_bytes ? result.available_bytes - payload
                                             : 0;
        if (payload == 0) {
            result.error = "La imagen está vacía.";
            return result;
        }
        if (payload > result.available_bytes) {
            result.error = "Se necesitan " + bytes_text(payload) +
                           " y el destino tiene " +
                           bytes_text(result.available_bytes) + ".";
            return result;
        }
        result.ok = true;
        return result;
    }

    if (config.mode == PrepMode::Builtin) {
        // El modo integrado usa la geometría P1; esta estimación sirve para que
        // la UI muestre un tamaño aproximado antes de construir la imagen.
        result.max_file_bytes = kFatMaxFileBytes;
        if (payload == 0) {
            payload = default_esp_bytes(config.device.logical_sector);
        }
        result.payload_bytes = payload;
        result.required_bytes = payload;
        result.free_after_bytes =
            payload < result.available_bytes ? result.available_bytes - payload
                                             : 0;
        if (payload > result.available_bytes) {
            result.error = "Se necesitan " + bytes_text(payload) +
                           " y el destino tiene " +
                           bytes_text(result.available_bytes) + ".";
            return result;
        }
        result.ok = true;
        return result;
    }

    result.max_file_bytes = kFatMaxFileBytes;
    if (payload == 0) {
        result.error = "La imagen está vacía.";
        return result;
    }
    if (config.format.cluster_bytes != 0 &&
        !is_supported_cluster_size(config.format.cluster_bytes)) {
        result.error = kClusterMessage;
        return result;
    }

    FatGeometry geometry;
    std::string fat_error;
    if (!fit_fat(config.fs, payload, files.size(), config.format.cluster_bytes,
                 geometry, fat_error)) {
        result.error = fat_error;
        return result;
    }

    const std::uint64_t partition_start = kMediaAlignmentBytes;
    const std::uint64_t backup_tables =
        config.scheme == PartitionScheme::Gpt ? kMediaAlignmentBytes : 0;
    const std::uint64_t sector =
        std::max<std::uint64_t>(config.device.logical_sector, 512);
    const std::uint64_t required =
        round_up(partition_start + geometry.volume_bytes + backup_tables, sector);

    result.required_bytes = required;
    result.overhead_bytes = required > payload ? required - payload : 0;
    result.free_after_bytes =
        required < result.available_bytes ? result.available_bytes - required
                                          : 0;
    if (required > result.available_bytes) {
        result.error = "Se necesitan " + bytes_text(required) +
                       " y el destino tiene " +
                       bytes_text(result.available_bytes) + ".";
        return result;
    }

    result.ok = true;
    return result;
}

ValidationReport validate_media_config(const MediaConfig& config,
                                       const ImageInfo& image) {
    ValidationReport report;
    const DeviceInfo& device = config.device;

    if (!is_supported_sector(device.logical_sector)) {
        add_issue(report, "logical_sector",
                  "El sector lógico debe ser de 512 o 4096 bytes.");
    }
    if (device.size_bytes == 0) {
        add_issue(report, "device.size_bytes",
                  "El dispositivo no reporta capacidad.");
    } else if (is_supported_sector(device.logical_sector) &&
               device.size_bytes % device.logical_sector != 0) {
        add_issue(report, "device.size_bytes",
                  "La capacidad no es múltiplo del sector lógico.");
    }
    if (!config.overwrite_confirmed) {
        add_issue(report, "overwrite_confirmed",
                  "Falta la casilla de confirmación de sobrescritura.");
    }

    const std::string path =
        !image.path.empty() ? image.path : config.image_path;

    switch (config.mode) {
    case PrepMode::Builtin:
        if (config.scheme != PartitionScheme::Gpt) {
            add_issue(report, "scheme", "El modo integrado usa GPT.");
        }
        if (config.target != FirmwareTarget::Uefi) {
            add_issue(report, "target", "El modo integrado usa UEFI.");
        }
        if (config.fs != FileSystemKind::Fat32) {
            add_issue(report, "filesystem", "El modo integrado usa FAT32.");
        }
        break;

    case PrepMode::Raw:
        if (path.empty()) {
            add_issue(report, "image_path",
                      "Elegí una imagen para escribir en bruto.");
        } else if (image.size_bytes == 0) {
            add_issue(report, "image.size_bytes",
                      "La imagen no reporta tamaño.");
        } else if (image.size_bytes > device.size_bytes) {
            add_issue(report, "image.size_bytes",
                      "La imagen mide " + bytes_text(image.size_bytes) +
                          " y el destino tiene " +
                          bytes_text(device.size_bytes) + ".");
        } else if ((image.requires_exact_size ||
                    image.kind == ImageKind::RawGpt) &&
                   image.size_bytes != device.size_bytes) {
            add_issue(report, "image.size_bytes", kExactGptMessage);
        }
        break;

    case PrepMode::IsoExtract: {
        if (path.empty()) {
            add_issue(report, "image_path", "Elegí una ISO para extraer.");
        }

        if (!is_iso_image(image)) {
            if (image.has_udf || image.kind == ImageKind::Udf) {
                add_issue(report, "image.kind", kUdfMessage);
            } else {
                add_issue(report, "image.kind", kNoIsoMessage);
            }
        } else if (config.target == FirmwareTarget::Hybrid) {
            add_issue(report, "target", "En extracción elegí BIOS o UEFI.");
        } else if (config.target == FirmwareTarget::Bios) {
            if (!has_boot(image.boot, BootSupport::Bios)) {
                add_issue(report, "target", kNoBiosMessage);
            }
            if (config.scheme == PartitionScheme::Gpt) {
                add_issue(report, "scheme", kBiosGptMessage);
            }
        } else if (config.target == FirmwareTarget::Uefi &&
                   !has_boot(image.boot, BootSupport::Uefi)) {
            add_issue(report, "target", kNoUefiMessage);
        }
        break;
    }
    }

    if (config.mode != PrepMode::Raw) {
        validate_volume_label(config.format.volume_label, report,
                              "format.volume_label");
        if (config.format.cluster_bytes != 0 &&
            !is_supported_cluster_size(config.format.cluster_bytes)) {
            add_issue(report, "format.cluster_bytes", kClusterMessage);
        }
    }

    // Raw ya comprobó el tamaño exacto. En los demás modos el estimador
    // concentra capacidad, límite de archivo y geometría FAT.
    if (config.mode != PrepMode::Raw &&
        (config.format.cluster_bytes == 0 ||
         is_supported_cluster_size(config.format.cluster_bytes))) {
        const CapacityEstimate capacity = estimate(config, image);
        if (!capacity.ok && !capacity.error.empty()) {
            add_issue(report, "capacity", capacity.error);
        }
    }

    return report;
}

CapabilityReport capabilities(const ImageInfo& image,
                              const MediaConfig& config) {
    CapabilityReport report;
    report.raw = true;

    const bool iso = is_iso_image(image);
    report.iso_extract = iso;
    if (!iso) {
        report.reasons.push_back(
            ValidationIssue{"mode", image.has_udf || image.kind == ImageKind::Udf
                                        ? kUdfMessage
                                        : kNoIsoMessage});
        return report;
    }

    if (has_boot(image.boot, BootSupport::Uefi)) {
        report.targets.push_back(FirmwareTarget::Uefi);
    } else {
        report.reasons.push_back(ValidationIssue{"target", kNoUefiMessage});
    }
    if (has_boot(image.boot, BootSupport::Bios)) {
        report.targets.push_back(FirmwareTarget::Bios);
    } else {
        report.reasons.push_back(ValidationIssue{"target", kNoBiosMessage});
    }

    // BIOS solo puede combinarse con MBR; UEFI admite ambos esquemas.
    if (config.target == FirmwareTarget::Bios) {
        report.schemes.push_back(PartitionScheme::Mbr);
        report.reasons.push_back(
            ValidationIssue{"scheme", kBiosGptMessage});
    } else {
        report.schemes.push_back(PartitionScheme::Gpt);
        report.schemes.push_back(PartitionScheme::Mbr);
    }

    for (FileSystemKind fs :
         {FileSystemKind::Fat32, FileSystemKind::Fat16}) {
        MediaConfig probe = config;
        probe.mode = PrepMode::IsoExtract;
        probe.fs = fs;
        const CapacityEstimate capacity = estimate(probe, image);
        if (capacity.ok) {
            report.filesystems.push_back(fs);
        } else if (!capacity.error.empty()) {
            report.reasons.push_back(
                ValidationIssue{"filesystem", capacity.error});
        }
    }

    return report;
}

} // namespace booteable
