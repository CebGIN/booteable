#include "partition/MbrWriter.hpp"

#include <algorithm>
#include <cstring>

#include "core/Bytes.hpp"

namespace booteable {
namespace {

constexpr std::size_t kMbrPartitionOffset = 446;
constexpr std::size_t kMbrPartitionCount = 4;
constexpr std::size_t kMbrEntrySize = 16;
constexpr std::size_t kMbrSignatureOffset = 510;
constexpr std::uint32_t kChsHeads = 255;
constexpr std::uint32_t kChsSectors = 63;

void write_chs(std::uint8_t* out, std::uint64_t lba, std::uint32_t heads,
               std::uint32_t sectors_per_track) {
    mbr_chs_for_lba(lba, heads, sectors_per_track, out);
}

} // namespace

void mbr_chs_for_lba(std::uint64_t lba, std::uint32_t heads,
                     std::uint32_t sectors_per_track, std::uint8_t out[3]) {
    if (out == nullptr) {
        return;
    }
    if (heads == 0) {
        heads = kChsHeads;
    }
    if (sectors_per_track == 0) {
        sectors_per_track = kChsSectors;
    }

    const std::uint64_t sectors = lba % sectors_per_track;
    const std::uint64_t total_heads = lba / sectors_per_track;
    const std::uint64_t cylinder = total_heads / heads;
    const std::uint64_t head = total_heads % heads;

    if (cylinder > 1023) {
        // Geometría clásica saturada. El firmware que usa LBA ignora estos
        // bytes; los que solo entienden CHS no pueden alcanzar el sector.
        out[0] = 0xFE;
        out[1] = 0xFF;
        out[2] = 0xFF;
        return;
    }

    out[0] = static_cast<std::uint8_t>(head);
    out[1] = static_cast<std::uint8_t>(
        ((cylinder >> 2) & 0xC0u) | (sectors & 0x3Fu));
    out[2] = static_cast<std::uint8_t>(cylinder & 0xFFu);
}

std::vector<std::uint8_t> MbrWriter::build(
    const PartitionLayout& layout,
    const std::vector<std::uint8_t>& boot_code) {
    std::vector<std::uint8_t> sector(layout.sector_size, 0);

    if (!boot_code.empty()) {
        const std::size_t take =
            std::min<std::size_t>(boot_code.size(), kMbrPartitionOffset);
        std::memcpy(sector.data(), boot_code.data(), take);
    }

    const std::size_t count =
        std::min<std::size_t>(layout.partitions.size(), kMbrPartitionCount);
    for (std::size_t index = 0; index < count; ++index) {
        const PartitionGeometry& partition = layout.partitions[index];
        std::uint8_t* entry =
            sector.data() + kMbrPartitionOffset + index * kMbrEntrySize;

        entry[0] = partition.active ? 0x80 : 0x00;
        write_chs(entry + 1, partition.first_lba, kChsHeads, kChsSectors);
        entry[4] = partition.mbr_type;
        write_chs(entry + 5, partition.last_lba(), kChsHeads, kChsSectors);
        put_le32(entry + 8, static_cast<std::uint32_t>(partition.first_lba));
        put_le32(entry + 12,
                 static_cast<std::uint32_t>(std::min<std::uint64_t>(
                     partition.sector_count, 0xFFFFFFFFull)));
    }

    sector[kMbrSignatureOffset] = 0x55;
    sector[kMbrSignatureOffset + 1] = 0xAA;
    return sector;
}

bool MbrWriter::parse(const std::uint8_t* sector, std::uint32_t sector_size,
                      MbrInfo& out, std::string& error) {
    out = MbrInfo{};
    if (sector == nullptr || sector_size < 512) {
        error = "El sector del MBR es demasiado pequeño.";
        return false;
    }
    if (sector[kMbrSignatureOffset] != 0x55 ||
        sector[kMbrSignatureOffset + 1] != 0xAA) {
        error = "El MBR no tiene la firma 0x55AA.";
        return false;
    }

    out.sector_size = sector_size;
    for (std::size_t index = 0; index < kMbrPartitionCount; ++index) {
        const std::uint8_t* entry =
            sector + kMbrPartitionOffset + index * kMbrEntrySize;
        const std::uint32_t first = read_le32(entry + 8);
        const std::uint32_t count = read_le32(entry + 12);
        if (entry[4] == 0 && first == 0 && count == 0) {
            continue;
        }

        MbrPartitionEntry partition;
        partition.active = entry[0] == 0x80;
        partition.type = entry[4];
        partition.first_lba = first;
        partition.sector_count = count;
        std::memcpy(partition.chs_first, entry + 1, 3);
        std::memcpy(partition.chs_last, entry + 5, 3);
        out.partitions.push_back(partition);
    }

    out.valid = true;
    return true;
}

} // namespace booteable
