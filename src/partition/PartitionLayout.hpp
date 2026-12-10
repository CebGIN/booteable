#ifndef BOOTEABLE_PARTITION_PARTITIONLAYOUT_HPP
#define BOOTEABLE_PARTITION_PARTITIONLAYOUT_HPP

#include <cstdint>
#include <string>
#include <vector>

#include "domain/Types.hpp"

namespace booteable {

// Una partición del medio extraído. El alcance de la parte 2 usa una sola
// partición de arranque, pero el tipo se mantiene como lista para que el
// verificador pueda comprobar solapamientos y para no cerrar la puerta a una
// partición de datos futura.
struct PartitionGeometry {
    std::string name = "boot";
    PartitionScheme scheme = PartitionScheme::Gpt;
    FileSystemKind fs = FileSystemKind::Fat32;
    std::uint64_t first_lba = 0;
    std::uint64_t sector_count = 0;
    bool active = false;
    std::uint8_t mbr_type = 0;
    std::string gpt_type; // GUID canónico de la ESP

    std::uint64_t last_lba() const {
        return sector_count == 0 ? first_lba : first_lba + sector_count - 1;
    }
    std::uint64_t bytes(std::uint32_t sector_size) const {
        return sector_count * static_cast<std::uint64_t>(sector_size);
    }
};

// Geometría completa del medio: MBR/GPT, la única partición y los LBA de las
// estructuras GPT primaria y de respaldo. La partición de arranque siempre
// empieza alineada a 1 MiB.
struct PartitionLayout {
    std::uint32_t sector_size = 512;
    std::uint64_t disk_bytes = 0;
    std::uint64_t total_sectors = 0;
    PartitionScheme scheme = PartitionScheme::Gpt;
    FirmwareTarget target = FirmwareTarget::Uefi;
    std::vector<PartitionGeometry> partitions;

    std::uint64_t first_usable_lba = 0;
    std::uint64_t last_usable_lba = 0;
    std::uint64_t primary_entries_lba = 0;
    std::uint32_t entry_sectors = 0;
    std::uint64_t backup_entries_lba = 0;
    std::uint64_t backup_header_lba = 0;

    const PartitionGeometry* boot_partition() const {
        return partitions.empty() ? nullptr : &partitions.front();
    }
};

struct PartitionLayoutSpec {
    PartitionScheme scheme = PartitionScheme::Gpt;
    FirmwareTarget target = FirmwareTarget::Uefi;
    FileSystemKind fs = FileSystemKind::Fat32;
    std::uint32_t sector_size = 512;
    std::uint64_t disk_bytes = 0;
};

struct PartitionLayoutResult {
    bool ok = false;
    PartitionLayout layout;
    std::string error;
};

// Calcula la geometría de una imagen extraída:
//   - una sola partición;
//   - inicio alineado a 1 MiB;
//   - GPT con tabla primaria, tabla de respaldo y cabecera de respaldo en el
//     último LBA;
//   - MBR clásico con la partición activa.
// Rechaza BIOS + GPT, destino híbrido y una ESP GPT que no sea FAT32.
PartitionLayoutResult compute_partition_layout(
    const PartitionLayoutSpec& spec);

// Comprueba que ninguna partición se solapa con otra ni con las estructuras
// reservadas del esquema. Se usa en pruebas y en el verificador.
bool partition_layout_has_overlaps(const PartitionLayout& layout);

} // namespace booteable

#endif // BOOTEABLE_PARTITION_PARTITIONLAYOUT_HPP
