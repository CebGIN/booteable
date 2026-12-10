#ifndef BOOTEABLE_ISO_ELTORITO_HPP
#define BOOTEABLE_ISO_ELTORITO_HPP

#include <cstdint>
#include <string>
#include <vector>

#include "image/ImageSource.hpp"

namespace booteable {

enum class ElToritoPlatform { Bios, Uefi, Other };

struct ElToritoEntry {
    ElToritoPlatform platform = ElToritoPlatform::Other;
    std::uint8_t media_type = 0;
    std::uint64_t image_lba = 0;
    std::uint64_t sector_count = 0;
};

struct ElToritoInfo {
    bool present = false;
    std::uint64_t catalog_lba = 0;
    std::vector<ElToritoEntry> entries;
    std::vector<std::string> warnings;
};

class ElTorito {
public:
    bool parse(const ImageSource& source, std::uint64_t catalog_lba,
               std::string& error);
    const ElToritoInfo& info() const { return info_; }

private:
    ElToritoInfo info_;
};

} // namespace booteable

#endif // BOOTEABLE_ISO_ELTORITO_HPP
