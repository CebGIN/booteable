#include "partition/GptWriter.hpp"

namespace booteable {

ImageLayout GptWriter::image_layout(const PartitionLayout& layout) {
    ImageLayout image;
    image.sector_size = layout.sector_size;
    image.total_sectors = layout.total_sectors;
    image.backup_header_lba = layout.backup_header_lba;
    image.backup_entries_lba = layout.backup_entries_lba;
    image.first_usable_lba = layout.first_usable_lba;
    image.last_usable_lba = layout.last_usable_lba;
    image.entry_sectors = layout.entry_sectors;

    const PartitionGeometry* boot = layout.boot_partition();
    if (boot != nullptr) {
        image.esp_first_lba = boot->first_lba;
        image.esp_sectors = boot->sector_count;
    }
    return image;
}

GptGuids GptWriter::guids() {
    return default_gpt_guids();
}

std::vector<std::uint8_t> GptWriter::protective_mbr(
    const PartitionLayout& layout) {
    return make_protective_mbr(image_layout(layout));
}

std::vector<std::uint8_t> GptWriter::primary(
    const PartitionLayout& layout, const std::string& volume_label) {
    return make_primary_gpt(image_layout(layout), guids(), volume_label);
}

std::vector<std::uint8_t> GptWriter::backup(
    const PartitionLayout& layout, const std::string& volume_label) {
    return make_backup_gpt(image_layout(layout), guids(), volume_label);
}

} // namespace booteable
