#include "partition/PartitionLayout.hpp"

#include <cstdint>
#include <string>

#include "TestHarness.hpp"

namespace {

using booteable::FileSystemKind;
using booteable::FirmwareTarget;
using booteable::PartitionGeometry;
using booteable::PartitionLayout;
using booteable::PartitionLayoutResult;
using booteable::PartitionLayoutSpec;
using booteable::PartitionScheme;

PartitionLayoutSpec make_spec(PartitionScheme scheme, FirmwareTarget target,
                              FileSystemKind fs, std::uint32_t sector,
                              std::uint64_t mib) {
    PartitionLayoutSpec spec;
    spec.scheme = scheme;
    spec.target = target;
    spec.fs = fs;
    spec.sector_size = sector;
    spec.disk_bytes = mib * booteable::kMib;
    return spec;
}

} // namespace

void run_partition_layout_tests() {
    {
        const PartitionLayoutResult result = booteable::compute_partition_layout(
            make_spec(PartitionScheme::Gpt, FirmwareTarget::Uefi,
                      FileSystemKind::Fat32, 512, 64));
        CHECK(result.ok);
        CHECK_EQ(result.layout.total_sectors, 131072ull);
        CHECK_EQ(result.layout.entry_sectors, 32u);
        CHECK_EQ(result.layout.first_usable_lba, 34ull);
        CHECK_EQ(result.layout.last_usable_lba, 131038ull);
        CHECK_EQ(result.layout.backup_header_lba, 131071ull);
        CHECK_EQ(result.layout.backup_entries_lba, 131039ull);
        CHECK_EQ(result.layout.partitions.size(), std::size_t{1});
        CHECK_EQ(result.layout.partitions[0].first_lba, 2048ull);
        CHECK_EQ(result.layout.partitions[0].sector_count, 128991ull);
        CHECK_EQ(result.layout.partitions[0].last_lba(), 131038ull);
        CHECK_EQ(result.layout.partitions[0].first_lba %
                     (booteable::kMediaAlignmentBytes / 512),
                 std::uint64_t{0});
        CHECK(result.layout.partitions[0].active);
        CHECK(!result.layout.partitions[0].gpt_type.empty());
        CHECK(!booteable::partition_layout_has_overlaps(result.layout));
    }

    {
        const PartitionLayoutResult result = booteable::compute_partition_layout(
            make_spec(PartitionScheme::Mbr, FirmwareTarget::Bios,
                      FileSystemKind::Fat16, 512, 64));
        CHECK(result.ok);
        CHECK_EQ(result.layout.partitions.size(), std::size_t{1});
        CHECK_EQ(result.layout.partitions[0].first_lba, 2048ull);
        CHECK_EQ(result.layout.partitions[0].last_lba(), 131071ull);
        CHECK_EQ(result.layout.partitions[0].sector_count, 129024ull);
        CHECK_EQ(static_cast<unsigned>(result.layout.partitions[0].mbr_type),
                 0x0Eu);
        CHECK(result.layout.partitions[0].active);
        CHECK(!booteable::partition_layout_has_overlaps(result.layout));
    }

    {
        const PartitionLayoutResult result = booteable::compute_partition_layout(
            make_spec(PartitionScheme::Mbr, FirmwareTarget::Uefi,
                      FileSystemKind::Fat32, 512, 64));
        CHECK(result.ok);
        CHECK_EQ(static_cast<unsigned>(result.layout.partitions[0].mbr_type),
                 0x0Cu);
    }

    {
        const PartitionLayoutResult result = booteable::compute_partition_layout(
            make_spec(PartitionScheme::Gpt, FirmwareTarget::Uefi,
                      FileSystemKind::Fat32, 4096, 320));
        CHECK(result.ok);
        CHECK_EQ(result.layout.total_sectors, 81920ull);
        CHECK_EQ(result.layout.entry_sectors, 4u);
        CHECK_EQ(result.layout.first_usable_lba, 6ull);
        CHECK_EQ(result.layout.last_usable_lba, 81914ull);
        CHECK_EQ(result.layout.partitions[0].first_lba, 256ull);
        CHECK_EQ(result.layout.partitions[0].sector_count, 81659ull);
        CHECK_EQ(result.layout.backup_header_lba, 81919ull);
        CHECK_EQ(result.layout.backup_entries_lba, 81915ull);
        CHECK(!booteable::partition_layout_has_overlaps(result.layout));
    }

    {
        const PartitionLayoutResult result = booteable::compute_partition_layout(
            make_spec(PartitionScheme::Gpt, FirmwareTarget::Bios,
                      FileSystemKind::Fat32, 512, 64));
        CHECK(!result.ok);
        CHECK_EQ(result.error,
                 std::string("BIOS con GPT requiere BIOS Boot Partition y un "
                             "cargador GRUB; elegí MBR."));
    }

    {
        const PartitionLayoutResult result = booteable::compute_partition_layout(
            make_spec(PartitionScheme::Mbr, FirmwareTarget::Hybrid,
                      FileSystemKind::Fat32, 512, 64));
        CHECK(!result.ok);
        CHECK_EQ(result.error, std::string("En extracción elegí BIOS o UEFI."));
    }

    {
        const PartitionLayoutResult result = booteable::compute_partition_layout(
            make_spec(PartitionScheme::Gpt, FirmwareTarget::Uefi,
                      FileSystemKind::Fat16, 512, 64));
        CHECK(!result.ok);
        CHECK_EQ(result.error, std::string("La ESP de GPT debe ser FAT32."));
    }

    {
        PartitionLayoutSpec spec = make_spec(PartitionScheme::Gpt,
                                             FirmwareTarget::Uefi,
                                             FileSystemKind::Fat32, 1024, 64);
        CHECK(!booteable::compute_partition_layout(spec).ok);

        spec = make_spec(PartitionScheme::Mbr, FirmwareTarget::Uefi,
                         FileSystemKind::Fat32, 512, 64);
        spec.disk_bytes += 1;
        CHECK(!booteable::compute_partition_layout(spec).ok);

        spec = make_spec(PartitionScheme::Gpt, FirmwareTarget::Uefi,
                         FileSystemKind::Fat32, 512, 1);
        CHECK(!booteable::compute_partition_layout(spec).ok);
    }

    {
        PartitionLayoutResult result = booteable::compute_partition_layout(
            make_spec(PartitionScheme::Gpt, FirmwareTarget::Uefi,
                      FileSystemKind::Fat32, 512, 64));
        CHECK(result.ok);

        PartitionLayout layout = result.layout;
        PartitionGeometry extra = layout.partitions.front();
        extra.first_lba = layout.partitions.front().last_lba() - 1;
        extra.sector_count = 100;
        layout.partitions.push_back(extra);
        CHECK(booteable::partition_layout_has_overlaps(layout));
    }
}
