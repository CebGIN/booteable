#include "domain/Validation.hpp"

#include <algorithm>
#include <cstdint>
#include <iomanip>
#include <limits>
#include <sstream>
#include <string>

namespace booteable {
namespace {

constexpr std::uint64_t kGptEntriesBytes = 128ull * 128ull;
// Reservas del estimador de capacidad. La partición empieza alineada a
// kMediaAlignmentBytes; dentro del volumen FAT se reservan metadatos, el
// cargador/configuración y un margen de seguridad. El constructor definitivo
// recalcula la geometría, pero el plan debe rechazar destinos imposibles antes
// de escribir nada.
constexpr std::uint64_t kFatMetadataReserve = 1ull * kMib;
constexpr std::uint64_t kBootConfigReserve = 1ull * kMib;
constexpr std::uint64_t kSafetyMarginBytes = 1ull * kMib;
constexpr std::uint64_t kFileEntryBytes = 512;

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
constexpr const char* kFat32TooLargeMessage = "El volumen no entra en FAT32.";
constexpr const char* kClusterMessage =
    "El clúster debe ser una potencia de dos entre 512 B y 64 KiB.";
constexpr const char* kOverflowMessage =
    "La imagen es demasiado grande para calcular la capacidad.";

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
    for (const ValidationIssue& existing : report.issues) {
        if (existing.field == field && existing.message == message) {
            return;
        }
    }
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

std::string text_with_unit(double value, const char* unit) {
    std::ostringstream stream;
    stream << std::fixed << std::setprecision(1) << value << ' ' << unit;
    return stream.str();
}

std::uint64_t min_clusters(FileSystemKind fs) {
    return fs == FileSystemKind::Fat16 ? kFat16MinClusters : kFat32MinClusters;
}

std::uint64_t max_clusters(FileSystemKind fs) {
    return fs == FileSystemKind::Fat16 ? kFat16MaxClusters : kFat32MaxClusters;
}

std::uint64_t min_volume_bytes(FileSystemKind fs) {
    return min_clusters(fs) * static_cast<std::uint64_t>(kMinClusterBytes);
}

bool cluster_count_ok(FileSystemKind fs, std::uint64_t clusters) {
    return clusters >= min_clusters(fs) && clusters <= max_clusters(fs);
}

const char* volume_error(FileSystemKind fs) {
    return fs == FileSystemKind::Fat16 ? kFat16TooLargeMessage
                                       : kFat32TooLargeMessage;
}

const char* chosen_cluster_error(FileSystemKind fs) {
    return fs == FileSystemKind::Fat16
               ? "El clúster elegido no entra en FAT16."
               : "El clúster elegido no entra en FAT32.";
}

std::uint16_t fat_entry_bytes(FileSystemKind fs) {
    return fs == FileSystemKind::Fat16 ? 2u : 4u;
}

struct FatGeometry {
    std::uint32_t cluster_bytes = 0;
    std::uint64_t volume_bytes = 0;
};

// Calcula una geometría FAT que quepa en el volumen. El volumen incluye
// reservas de metadatos, cargador/configuración y margen de seguridad, además
// de las dos copias de la FAT. Se prueban los tamaños de clúster de menor a
// mayor para conservar el tamaño histórico de P1 cuando sea posible.
bool fit_fat(FileSystemKind fs, std::uint64_t payload, std::size_t file_count,
             std::uint32_t requested_cluster, std::uint32_t logical_sector,
             FatGeometry& geometry, std::string& error) {
    std::uint64_t entry_bytes = 0;
    if (!checked_mul(static_cast<std::uint64_t>(file_count), kFileEntryBytes,
                     entry_bytes)) {
        error = kOverflowMessage;
        return false;
    }

    std::uint64_t base = 0;
    if (!checked_add(payload, entry_bytes, base) ||
        !checked_add(base, kFatMetadataReserve, base) ||
        !checked_add(base, kBootConfigReserve, base) ||
        !checked_add(base, kSafetyMarginBytes, base)) {
        error = kOverflowMessage;
        return false;
    }

    // Un volumen FAT32 no puede superar los sectores que entran en
    // BPB_TotSec32. Con sector de 512 B eso son ~2 TiB, aunque el máximo por
    // cantidad de clústeres sea mayor.
    const std::uint64_t sector =
        std::max<std::uint64_t>(logical_sector, kMinClusterBytes);
    const std::uint64_t sector_limit =
        static_cast<std::uint64_t>(std::numeric_limits<std::uint32_t>::max()) *
        sector;
    const std::uint64_t maximum_volume =
        std::min(max_clusters(fs) * static_cast<std::uint64_t>(kMaxClusterBytes),
                 sector_limit);
    if (base > maximum_volume) {
        error = volume_error(fs);
        return false;
    }

    const std::uint64_t minimum_volume = min_volume_bytes(fs);
    const std::uint32_t first_cluster =
        std::max<std::uint32_t>(kMinClusterBytes, logical_sector);
    std::uint64_t chosen_volume = 0;
    std::uint32_t chosen_cluster = 0;

    for (std::uint32_t cluster = first_cluster;
         cluster <= kMaxClusterBytes; cluster <<= 1) {
        if (requested_cluster != 0 && cluster != requested_cluster) {
            continue;
        }

        std::uint64_t volume = std::max(base, minimum_volume);
        bool overflow = false;
        // La FAT depende de la cantidad de clústeres y el volumen depende de la
        // FAT. Unos pocos pasos alcanzan el punto fijo; cada paso solo agrega
        // overhead, así que la cota es conservadora.
        for (int pass = 0; pass < 16; ++pass) {
            const std::uint64_t clusters = volume / cluster;
            std::uint64_t entries = 0;
            std::uint64_t fat_bytes = 0;
            std::uint64_t fat_total = 0;
            std::uint64_t candidate = 0;
            std::uint64_t rounded = 0;
            if (!checked_add(clusters, 16, entries) ||
                !checked_mul(entries, fat_entry_bytes(fs), fat_bytes) ||
                !checked_mul(fat_bytes, 2, fat_total) ||
                !checked_add(base, fat_total, candidate) ||
                !checked_round_up(std::max(candidate, minimum_volume), cluster,
                                  rounded)) {
                overflow = true;
                break;
            }
            if (rounded == volume) {
                break;
            }
            volume = rounded;
        }

        if (overflow) {
            error = kOverflowMessage;
            return false;
        }
        if (volume > maximum_volume) {
            continue;
        }

        const std::uint64_t clusters = volume / cluster;
        if (!cluster_count_ok(fs, clusters)) {
            continue;
        }

        chosen_cluster = cluster;
        chosen_volume = volume;
        break;
    }

    if (chosen_cluster == 0) {
        error = requested_cluster != 0 ? chosen_cluster_error(fs)
                                       : volume_error(fs);
        return false;
    }

    geometry.cluster_bytes = chosen_cluster;
    geometry.volume_bytes = chosen_volume;
    return true;
}

bool is_iso_image(const ImageInfo& image) {
    return image.has_iso9660 || image.kind == ImageKind::Iso9660 ||
           image.kind == ImageKind::IsoHybrid;
}

} // namespace

bool checked_add(std::uint64_t left, std::uint64_t right,
                 std::uint64_t& out) {
    if (left > std::numeric_limits<std::uint64_t>::max() - right) {
        return false;
    }
    out = left + right;
    return true;
}

bool checked_mul(std::uint64_t left, std::uint64_t right,
                 std::uint64_t& out) {
    if (left != 0 &&
        right > std::numeric_limits<std::uint64_t>::max() / left) {
        return false;
    }
    out = left * right;
    return true;
}

bool checked_round_up(std::uint64_t value, std::uint64_t alignment,
                      std::uint64_t& out) {
    if (alignment == 0) {
        out = value;
        return true;
    }
    const std::uint64_t remainder = value % alignment;
    if (remainder == 0) {
        out = value;
        return true;
    }
    return checked_add(value, alignment - remainder, out);
}

std::optional<std::uint64_t> checked_add(std::uint64_t left,
                                         std::uint64_t right) {
    std::uint64_t result = 0;
    if (!checked_add(left, right, result)) {
        return std::nullopt;
    }
    return result;
}

std::optional<std::uint64_t> checked_mul(std::uint64_t left,
                                         std::uint64_t right) {
    std::uint64_t result = 0;
    if (!checked_mul(left, right, result)) {
        return std::nullopt;
    }
    return result;
}

std::optional<std::uint64_t> checked_round_up(std::uint64_t value,
                                              std::uint64_t alignment) {
    std::uint64_t result = 0;
    if (!checked_round_up(value, alignment, result)) {
        return std::nullopt;
    }
    return result;
}

std::string bytes_text(std::uint64_t bytes) {
    constexpr std::uint64_t kKib = 1024ull;
    constexpr std::uint64_t kMibLocal = 1024ull * kKib;
    constexpr std::uint64_t kGib = 1024ull * kMibLocal;

    if (bytes >= kGib) {
        return text_with_unit(
            static_cast<double>(bytes) / static_cast<double>(kGib), "GiB");
    }
    if (bytes >= kMibLocal) {
        return text_with_unit(
            static_cast<double>(bytes) / static_cast<double>(kMibLocal), "MiB");
    }
    if (bytes >= kKib) {
        return text_with_unit(
            static_cast<double>(bytes) / static_cast<double>(kKib), "KiB");
    }
    return std::to_string(bytes) + " B";
}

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
        const std::uint64_t esp_first_lba = kMediaAlignmentBytes / sector;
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
    if (config.mode == PrepMode::Raw) {
        // Raw copia la imagen completa: no formatea ni elige FS y el límite de
        // archivo de FAT no aplica.
        result.max_file_bytes = 0;
        result.payload_bytes = image.size_bytes;
        result.overhead_bytes = 0;
        result.required_bytes = image.size_bytes;
        result.free_after_bytes =
            image.size_bytes < result.available_bytes
                ? result.available_bytes - image.size_bytes
                : 0;
        if (image.size_bytes == 0) {
            result.error = "La imagen está vacía.";
            return result;
        }
        if (image.size_bytes > result.available_bytes) {
            result.error = "Se necesitan " + bytes_text(image.size_bytes) +
                           " y el destino tiene " +
                           bytes_text(result.available_bytes) + ".";
            return result;
        }
        result.ok = true;
        return result;
    }

    if (config.mode == PrepMode::Builtin) {
        // El modo integrado no usa la imagen elegida: la geometría P1 depende
        // solo del sector y del tamaño por defecto. Ignorar `image` y `files`
        // evita rechazar (o aceptar) un destino por una ISO ajena al builtin.
        result.max_file_bytes = kFatMaxFileBytes;
        payload = default_esp_bytes(config.device.logical_sector);
        result.payload_bytes = payload;
        result.required_bytes = payload;
        result.free_after_bytes =
            payload < result.available_bytes
                ? result.available_bytes - payload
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
    if (!files.empty()) {
        for (const MediaFile& file : files) {
            if (file.size_bytes > kFatMaxFileBytes) {
                result.payload_bytes = payload;
                result.required_bytes = payload;
                result.error = "El archivo '" + file.path + "' mide " +
                               bytes_text(file.size_bytes) +
                               " y FAT32/FAT16 admite 4 GiB − 1.";
                return result;
            }
            if (!checked_add(payload, file.size_bytes, payload)) {
                result.error = kOverflowMessage;
                return result;
            }
        }
    } else {
        payload = image.size_bytes;
    }
    result.payload_bytes = payload;

    if (payload == 0) {
        result.error = "La imagen está vacía.";
        return result;
    }
    if (config.format.cluster_bytes != 0 &&
        !is_supported_cluster_size(config.format.cluster_bytes)) {
        result.error = kClusterMessage;
        return result;
    }

    const std::uint32_t logical_sector =
        std::max<std::uint32_t>(config.device.logical_sector, kMinClusterBytes);
    FatGeometry geometry;
    std::string fat_error;
    if (!fit_fat(config.fs, payload, files.size(), config.format.cluster_bytes,
                 logical_sector, geometry, fat_error)) {
        result.error = fat_error;
        return result;
    }

    const std::uint64_t backup_tables =
        config.scheme == PartitionScheme::Gpt ? kMediaAlignmentBytes : 0;
    const std::uint64_t sector = logical_sector;
    std::uint64_t required = 0;
    if (!checked_add(kMediaAlignmentBytes, geometry.volume_bytes, required) ||
        !checked_add(required, backup_tables, required) ||
        !checked_round_up(required, sector, required)) {
        result.error = kOverflowMessage;
        return result;
    }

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
                                       const ImageInfo& image,
                                       const std::vector<MediaFile>& files) {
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
    const bool is_iso = is_iso_image(image);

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

    case PrepMode::IsoExtract:
        if (path.empty()) {
            // Sin ruta no hay imagen que inspeccionar: basta con pedirla. No se
            // agrega además un motivo de image.kind duplicado.
            add_issue(report, "image_path", "Elegí una ISO para extraer.");
        } else if (!is_iso) {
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

    if (config.mode != PrepMode::Raw) {
        validate_volume_label(config.format.volume_label, report,
                              "format.volume_label");
        if (config.format.cluster_bytes != 0 &&
            !is_supported_cluster_size(config.format.cluster_bytes)) {
            add_issue(report, "format.cluster_bytes", kClusterMessage);
        }
    }

    // La capacidad se calcula solo cuando hay un destino y una imagen que
    // estimar: sin ruta o sin una ISO válida ya hay un issue más específico y
    // no se duplica. La lista de archivos permite aplicar el límite de 4 GiB − 1
    // y estimar el contenido extraído en lugar del tamaño total de la ISO.
    const bool capacity_applies =
        device.size_bytes != 0 &&
        (config.mode == PrepMode::Builtin ||
         (config.mode == PrepMode::IsoExtract && !path.empty() && is_iso));
    if (capacity_applies &&
        (config.format.cluster_bytes == 0 ||
         is_supported_cluster_size(config.format.cluster_bytes))) {
        const CapacityEstimate capacity = estimate(config, image, files);
        if (!capacity.ok && !capacity.error.empty()) {
            add_issue(report, "capacity", capacity.error);
        }
    }

    return report;
}

CapabilityReport capabilities(const ImageInfo& image,
                              const MediaConfig& config) {
    CapabilityReport report;
    // La imagen integrada de la parte 1 está siempre disponible: su geometría
    // no depende de la imagen elegida y el runner la construye desde el EFI
    // incrustado.
    report.builtin = true;
    report.raw = true;

    auto add_reason = [&report](const char* field, const std::string& message) {
        for (const ValidationIssue& existing : report.reasons) {
            if (existing.field == field && existing.message == message) {
                return;
            }
        }
        report.reasons.push_back(ValidationIssue{field, message});
    };
    auto add_scheme = [&report](PartitionScheme scheme) {
        if (std::find(report.schemes.begin(), report.schemes.end(), scheme) ==
            report.schemes.end()) {
            report.schemes.push_back(scheme);
        }
    };
    auto add_target = [&report](FirmwareTarget target) {
        if (std::find(report.targets.begin(), report.targets.end(), target) ==
            report.targets.end()) {
            report.targets.push_back(target);
        }
    };
    auto add_filesystem = [&report](FileSystemKind fs) {
        if (std::find(report.filesystems.begin(), report.filesystems.end(),
                      fs) == report.filesystems.end()) {
            report.filesystems.push_back(fs);
        }
    };

    const bool iso = is_iso_image(image);
    report.iso_extract = iso;

    if (config.mode == PrepMode::Builtin) {
        // Opciones fijas del modo integrado, las mismas que exige
        // validate_media_config. La UI las muestra sin ofrecer alternativas.
        add_scheme(PartitionScheme::Gpt);
        add_target(FirmwareTarget::Uefi);
        add_filesystem(FileSystemKind::Fat32);
        return report;
    }

    if (!iso) {
        add_reason("image.kind", image.has_udf || image.kind == ImageKind::Udf
                                     ? kUdfMessage
                                     : kNoIsoMessage);
        return report;
    }

    const bool uefi_available = has_boot(image.boot, BootSupport::Uefi);
    const bool bios_available = has_boot(image.boot, BootSupport::Bios);
    if (uefi_available) {
        add_target(FirmwareTarget::Uefi);
    } else {
        add_reason("target", kNoUefiMessage);
    }
    if (bios_available) {
        add_target(FirmwareTarget::Bios);
    } else {
        add_reason("target", kNoBiosMessage);
    }

    // Los esquemas se ofrecen según el destino elegido. Con BIOS nunca aparece
    // GPT, aunque el destino BIOS no esté disponible: así la UI no muestra una
    // combinación que la matriz rechaza. Si el destino aún no es viable se usa
    // la unión de los esquemas recuperables.
    if (config.target == FirmwareTarget::Bios) {
        if (bios_available || uefi_available) {
            add_scheme(PartitionScheme::Mbr);
        }
        if (bios_available) {
            add_reason("scheme", kBiosGptMessage);
        }
    } else if (config.target == FirmwareTarget::Uefi) {
        if (uefi_available) {
            add_scheme(PartitionScheme::Gpt);
            add_scheme(PartitionScheme::Mbr);
        } else if (bios_available) {
            add_scheme(PartitionScheme::Mbr);
        }
    } else {
        if (uefi_available) {
            add_scheme(PartitionScheme::Gpt);
            add_scheme(PartitionScheme::Mbr);
        } else if (bios_available) {
            add_scheme(PartitionScheme::Mbr);
        }
        add_reason("target", "En extracción elegí BIOS o UEFI.");
    }

    for (FileSystemKind fs :
         {FileSystemKind::Fat32, FileSystemKind::Fat16}) {
        MediaConfig probe = config;
        probe.mode = PrepMode::IsoExtract;
        probe.fs = fs;
        const CapacityEstimate capacity = estimate(probe, image);
        if (capacity.ok) {
            add_filesystem(fs);
        } else if (!capacity.error.empty()) {
            add_reason("filesystem", capacity.error);
        }
    }

    return report;
}

} // namespace booteable
