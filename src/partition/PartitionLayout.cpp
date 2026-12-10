#include "partition/PartitionLayout.hpp"

#include <limits>

#include "domain/Validation.hpp"
#include "image/GptWriter.hpp"

namespace booteable {
namespace {

constexpr std::uint64_t kGptEntriesBytes = 128ull * 128ull;

constexpr const char* kBiosGptMessage =
    "BIOS con GPT requiere BIOS Boot Partition y un cargador GRUB; elegí MBR.";
constexpr const char* kHybridMessage = "En extracción elegí BIOS o UEFI.";
constexpr const char* kEspFsMessage = "La ESP de GPT debe ser FAT32.";

PartitionLayoutResult fail(PartitionLayoutResult result,
                           const std::string& message) {
    result.ok = false;
    result.error = message;
    return result;
}

std::uint8_t mbr_type_for(FileSystemKind fs) {
    return fs == FileSystemKind::Fat16 ? 0x0E : 0x0C;
}

} // namespace

PartitionLayoutResult compute_partition_layout(
    const PartitionLayoutSpec& spec) {
    PartitionLayoutResult result;

    if (!is_supported_sector(spec.sector_size)) {
        return fail(result, "El sector lógico debe ser 512 o 4096.");
    }
    if (spec.disk_bytes == 0) {
        return fail(result, "El tamaño del medio debe ser mayor que cero.");
    }
    if (spec.disk_bytes % spec.sector_size != 0) {
        return fail(result,
                    "El tamaño del medio no es múltiplo del sector lógico.");
    }
    if (spec.target == FirmwareTarget::Hybrid) {
        return fail(result, kHybridMessage);
    }
    if (spec.target == FirmwareTarget::Bios &&
        spec.scheme == PartitionScheme::Gpt) {
        return fail(result, kBiosGptMessage);
    }
    if (spec.scheme == PartitionScheme::Gpt &&
        spec.fs != FileSystemKind::Fat32) {
        return fail(result, kEspFsMessage);
    }

    const std::uint64_t sector = spec.sector_size;
    const std::uint64_t total_sectors = spec.disk_bytes / sector;
    const std::uint64_t entry_sectors = (kGptEntriesBytes + sector - 1) / sector;
    const std::uint64_t alignment_sectors = kMediaAlignmentBytes / sector;
    const std::uint64_t first_usable =
        spec.scheme == PartitionScheme::Gpt ? 2 + entry_sectors : 1;

    // La partición siempre empieza en el primer múltiplo de 1 MiB que no pise
    // la GPT primaria. Con 512 y 4096 el múltiplo natural ya queda después de
    // las entradas primarias.
    std::uint64_t first_lba = alignment_sectors;
    if (first_lba < first_usable) {
        const std::uint64_t extra = first_usable - first_lba;
        const std::uint64_t blocks =
            (extra + alignment_sectors - 1) / alignment_sectors;
        if (blocks >
            (std::numeric_limits<std::uint64_t>::max() - first_lba) /
                alignment_sectors) {
            return fail(result, "La geometría de la partición desborda.");
        }
        first_lba += blocks * alignment_sectors;
    }

    std::uint64_t last_usable = 0;
    switch (spec.scheme) {
    case PartitionScheme::Gpt:
        if (total_sectors <= 2 + 2 * entry_sectors) {
            return fail(result, "El medio es demasiado pequeño para la GPT.");
        }
        last_usable = total_sectors - 2 - entry_sectors;
        break;
    case PartitionScheme::Mbr:
        if (total_sectors <= 1) {
            return fail(result, "El medio es demasiado pequeño para el MBR.");
        }
        last_usable = total_sectors - 1;
        break;
    }

    if (first_lba >= last_usable) {
        return fail(result, "El medio no tiene espacio para una partición.");
    }

    PartitionLayout layout;
    layout.sector_size = spec.sector_size;
    layout.disk_bytes = spec.disk_bytes;
    layout.total_sectors = total_sectors;
    layout.scheme = spec.scheme;
    layout.target = spec.target;
    layout.entry_sectors = static_cast<std::uint32_t>(entry_sectors);
    layout.first_usable_lba = first_usable;
    layout.last_usable_lba = last_usable;
    layout.primary_entries_lba = spec.scheme == PartitionScheme::Gpt ? 2 : 0;
    layout.backup_header_lba =
        spec.scheme == PartitionScheme::Gpt ? total_sectors - 1 : 0;
    layout.backup_entries_lba =
        spec.scheme == PartitionScheme::Gpt ? total_sectors - 1 - entry_sectors
                                            : 0;

    PartitionGeometry partition;
    partition.name = "boot";
    partition.scheme = spec.scheme;
    partition.fs = spec.fs;
    partition.first_lba = first_lba;
    partition.sector_count = last_usable - first_lba + 1;
    partition.active = true;
    partition.mbr_type = mbr_type_for(spec.fs);
    if (spec.scheme == PartitionScheme::Gpt) {
        partition.gpt_type = format_guid(esp_type_guid());
    }
    layout.partitions.push_back(partition);

    if (partition_layout_has_overlaps(layout)) {
        return fail(result, "La partición se solapa con las tablas del medio.");
    }

    result.ok = true;
    result.layout = layout;
    return result;
}

bool partition_layout_has_overlaps(const PartitionLayout& layout) {
    for (std::size_t index = 0; index < layout.partitions.size(); ++index) {
        const PartitionGeometry& current = layout.partitions[index];
        if (current.first_lba < 1 || current.sector_count == 0 ||
            current.last_lba() < current.first_lba) {
            return true;
        }
        if (current.last_lba() >= layout.total_sectors) {
            return true;
        }
        for (std::size_t other = index + 1; other < layout.partitions.size();
             ++other) {
            const PartitionGeometry& candidate = layout.partitions[other];
            if (current.first_lba <= candidate.last_lba() &&
                candidate.first_lba <= current.last_lba()) {
                return true;
            }
        }
    }

    if (layout.scheme == PartitionScheme::Gpt) {
        // MBR (LBA 0), cabecera primaria (LBA 1) y entradas (desde LBA 2).
        const std::uint64_t primary_end = 2ull + layout.entry_sectors;
        const std::uint64_t backup_start = layout.backup_entries_lba;
        for (const PartitionGeometry& partition : layout.partitions) {
            if (partition.first_lba < primary_end ||
                partition.last_lba() >= backup_start) {
                return true;
            }
        }
    }
    return false;
}

} // namespace booteable
