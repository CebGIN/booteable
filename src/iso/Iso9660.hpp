#ifndef BOOTEABLE_ISO_ISO9660_HPP
#define BOOTEABLE_ISO_ISO9660_HPP

#include <cstdint>
#include <string>
#include <vector>

#include "image/ImageSource.hpp"

namespace booteable {

struct IsoEntry {
    std::string path;
    std::uint64_t offset = 0;
    std::uint64_t size_bytes = 0;
};

struct IsoInfo {
    bool present = false;
    bool joliet = false;
    bool rock_ridge = false;
    std::string volume_label;
    std::uint32_t block_size = 2048;
    std::uint64_t boot_catalog_lba = 0;
    std::vector<IsoEntry> files;
    std::vector<std::string> warnings;
};

class Iso9660 {
public:
    bool parse(const ImageSource& source, std::string& error);
    const IsoInfo& info() const { return info_; }

private:
    IsoInfo info_;
};

} // namespace booteable

#endif // BOOTEABLE_ISO_ISO9660_HPP
