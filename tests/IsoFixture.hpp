#ifndef BOOTEABLE_TESTS_ISOFIXTURE_HPP
#define BOOTEABLE_TESTS_ISOFIXTURE_HPP

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "image/ImageSource.hpp"

namespace booteable::test {

class MemoryImage final : public ImageSource {
public:
    explicit MemoryImage(std::uint64_t size_bytes = 0)
        : bytes_(static_cast<std::size_t>(size_bytes), 0) {}

    std::uint64_t size() const override { return bytes_.size(); }
    bool read_at(std::uint64_t offset, void* data, std::size_t length,
                 std::string& error) const override;
    void write_at(std::uint64_t offset, const void* data, std::size_t length);
    bool save(const std::string& path, std::string& error) const;

    std::vector<std::uint8_t>& bytes() { return bytes_; }
    const std::vector<std::uint8_t>& bytes() const { return bytes_; }

private:
    std::vector<std::uint8_t> bytes_;
};

struct IsoFixtureOptions {
    bool joliet = true;
    bool rock_ridge = false;
    bool bios = true;
    bool uefi = true;
    bool visible_efi = true;
    bool visible_bios = true;
    bool corrupt_checksum = false;
    bool duplicate = false;
    bool invalid_path = false;
    bool cycle = false;
    std::string label = "TESTISO";
};

void put_be16(std::vector<std::uint8_t>& data, std::size_t offset,
              std::uint16_t value);
void put_be32(std::vector<std::uint8_t>& data, std::size_t offset,
              std::uint32_t value);

bool build_iso(MemoryImage& image, const IsoFixtureOptions& options,
               std::string& error);

} // namespace booteable::test

#endif // BOOTEABLE_TESTS_ISOFIXTURE_HPP
