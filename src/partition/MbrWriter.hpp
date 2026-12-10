#ifndef BOOTEABLE_PARTITION_MBRWRITER_HPP
#define BOOTEABLE_PARTITION_MBRWRITER_HPP

#include <cstdint>
#include <string>
#include <vector>

#include "partition/PartitionLayout.hpp"

namespace booteable {

// Entrada de la tabla de particiones MBR tal como se lee del sector 0.
struct MbrPartitionEntry {
    bool active = false;
    std::uint8_t type = 0;
    std::uint64_t first_lba = 0;
    std::uint64_t sector_count = 0;
    std::uint8_t chs_first[3] = {0, 0, 0};
    std::uint8_t chs_last[3] = {0, 0, 0};
};

struct MbrInfo {
    bool valid = false;
    std::uint32_t sector_size = 512;
    std::vector<MbrPartitionEntry> partitions;
};

// Escritor de MBR clásico. El código de arranque es opcional: en WP11 el MBR
// solo describe la partición FAT; WP12 puede aportar el sector de arranque de
// SYSLINUX cuando el destino sea BIOS.
class MbrWriter {
public:
    static std::vector<std::uint8_t> build(
        const PartitionLayout& layout,
        const std::vector<std::uint8_t>& boot_code = {});

    static bool parse(const std::uint8_t* sector, std::uint32_t sector_size,
                      MbrInfo& out, std::string& error);
};

// CHS saturado que usan los MBR modernos cuando el disco supera el límite de
// la geometría clásica. Se expone para las pruebas.
void mbr_chs_for_lba(std::uint64_t lba, std::uint32_t heads,
                     std::uint32_t sectors_per_track, std::uint8_t out[3]);

} // namespace booteable

#endif // BOOTEABLE_PARTITION_MBRWRITER_HPP
