#include "IsoFixture.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>

#include "core/Bytes.hpp"

namespace booteable::test {
namespace {

constexpr std::size_t kSector = 2048;
constexpr std::size_t kTotalSectors = 64;
constexpr std::uint32_t kRootLba = 22;
constexpr std::uint32_t kEfiLba = 23;
constexpr std::uint32_t kBootLba = 24;
constexpr std::uint32_t kIsolinuxLba = 25;
constexpr std::uint32_t kSvdRootLba = 40;
constexpr std::uint32_t kSvdEfiLba = 41;
constexpr std::uint32_t kSvdBootLba = 42;
constexpr std::uint32_t kSvdIsolinuxLba = 43;
constexpr std::uint32_t kCatalogLba = 20;

void put_ascii(std::vector<std::uint8_t>& data, std::size_t offset,
               std::size_t length, const std::string& text) {
    for (std::size_t index = 0; index < length; ++index) {
        data[offset + index] =
            index < text.size() ? static_cast<std::uint8_t>(text[index]) : 0x20;
    }
}

void put_joliet(std::vector<std::uint8_t>& data, std::size_t offset,
                std::size_t characters, const std::string& text) {
    for (std::size_t index = 0; index < characters; ++index) {
        put_be16(data, offset + index * 2,
                 index < text.size()
                     ? static_cast<std::uint16_t>(
                           static_cast<unsigned char>(text[index]))
                     : 0x20);
    }
}

std::string lower(const std::string& text) {
    std::string result = text;
    std::transform(result.begin(), result.end(), result.begin(),
                   [](unsigned char character) {
                       return static_cast<char>(std::tolower(character));
                   });
    return result;
}

std::vector<std::uint8_t> make_record(std::uint32_t lba, std::uint32_t size,
                                      bool directory, const std::string& name,
                                      bool joliet, bool rock_ridge) {
    const std::size_t identifier = joliet ? name.size() * 2 : name.size();
    const std::size_t system_use =
        rock_ridge ? 4 + (name.empty() ? 0 : 5 + name.size()) : 0;
    std::size_t length = 33 + identifier + (identifier % 2 == 0 ? 1 : 0) +
                        system_use;
    length = (length + 1) & ~static_cast<std::size_t>(1);

    std::vector<std::uint8_t> record(length, 0);
    record[0] = static_cast<std::uint8_t>(length);
    put_le32(record.data() + 2, lba);
    put_le32(record.data() + 6, lba);
    put_le32(record.data() + 10, size);
    put_le32(record.data() + 14, size);
    record[25] = directory ? 0x02 : 0x00;
    record[32] = static_cast<std::uint8_t>(identifier);
    if (joliet) {
        for (std::size_t index = 0; index < name.size(); ++index) {
            put_be16(record, 33 + index * 2,
                     static_cast<std::uint16_t>(
                         static_cast<unsigned char>(name[index])));
        }
    } else {
        std::memcpy(record.data() + 33, name.data(), name.size());
    }
    if (rock_ridge) {
        std::size_t position = 33 + identifier + (identifier % 2 == 0 ? 1 : 0);
        record[position] = 'R';
        record[position + 1] = 'R';
        record[position + 2] = 4;
        record[position + 3] = 1;
        position += 4;
        if (!name.empty()) {
            const std::string rr_name = lower(name);
            record[position] = 'N';
            record[position + 1] = 'M';
            record[position + 2] =
                static_cast<std::uint8_t>(5 + rr_name.size());
            record[position + 3] = 1;
            record[position + 4] = 0;
            std::memcpy(record.data() + position + 5, rr_name.data(),
                        rr_name.size());
        }
    }
    return record;
}

std::vector<std::uint8_t> make_root_record(std::uint32_t lba,
                                           bool rock_ridge) {
    std::vector<std::uint8_t> record = make_record(
        lba, static_cast<std::uint32_t>(kSector), true, "", false, rock_ridge);
    record[32] = 1;
    record[33] = 0;
    return record;
}

void append(std::vector<std::uint8_t>& directory,
            const std::vector<std::uint8_t>& record) {
    directory.insert(directory.end(), record.begin(), record.end());
}

std::vector<std::uint8_t> make_descriptor(std::uint8_t type,
                                          const std::string& label,
                                          bool joliet, bool rock_ridge,
                                          std::uint32_t root_lba) {
    std::vector<std::uint8_t> descriptor(kSector, 0);
    descriptor[0] = type;
    std::memcpy(descriptor.data() + 1, "CD001", 5);
    descriptor[6] = 1;
    if (joliet) {
        descriptor[88] = 0x25;
        descriptor[89] = 0x2F;
        descriptor[90] = 0x45;
        put_joliet(descriptor, 40, 16, label);
    } else {
        put_ascii(descriptor, 40, 32, label);
    }
    put_le32(descriptor.data() + 80, static_cast<std::uint32_t>(kTotalSectors));
    put_le32(descriptor.data() + 84, static_cast<std::uint32_t>(kTotalSectors));
    if (joliet) {
        descriptor[87] = 3;
    }
    put_le16(descriptor.data() + 120, 1);
    put_le16(descriptor.data() + 122, 1);
    put_le16(descriptor.data() + 128, static_cast<std::uint16_t>(kSector));
    put_le16(descriptor.data() + 130, static_cast<std::uint16_t>(kSector));
    put_le32(descriptor.data() + 140, 10);
    put_le32(descriptor.data() + 144, 10);
    put_le32(descriptor.data() + 148, 10);

    const std::vector<std::uint8_t> root =
        make_root_record(root_lba, rock_ridge);
    std::memcpy(descriptor.data() + 156, root.data(), root.size());
    return descriptor;
}

std::vector<std::uint8_t> make_catalog(const IsoFixtureOptions& options) {
    std::vector<std::uint8_t> catalog(kSector, 0);
    catalog[0] = 1;
    catalog[1] = options.bios ? 0x00 : 0xEF;
    catalog[28] = 0x55;
    catalog[29] = 0xAA;
    catalog[30] = 0x55;
    catalog[31] = 0xAA;

    std::uint32_t sum = 0;
    for (std::size_t index = 0; index < 32; index += 2) {
        sum += booteable::read_le16(catalog.data() + index);
    }
    put_le16(catalog.data() + 4,
             static_cast<std::uint16_t>((0x10000u - sum) & 0xFFFFu));
    if (options.corrupt_checksum) {
        catalog[4] ^= 0x01;
    }

    std::size_t position = 32;
    catalog[position] = 0x88;
    catalog[position + 1] = 0;
    put_le16(catalog.data() + position + 4, 1);
    put_le32(catalog.data() + position + 6, 21);
    position += 32;

    if (options.bios && options.uefi) {
        catalog[position] = 0x90;
        catalog[position + 1] = 0xEF;
        put_le16(catalog.data() + position + 2, 1);
        position += 32;
        catalog[position] = 0x88;
        catalog[position + 1] = 0;
        put_le16(catalog.data() + position + 4, 1);
        put_le32(catalog.data() + position + 6, 21);
    }
    return catalog;
}

void write_sector(MemoryImage& image, std::uint32_t lba,
                  const std::vector<std::uint8_t>& data) {
    image.write_at(static_cast<std::uint64_t>(lba) * kSector, data.data(),
                   std::min(data.size(), kSector));
}

} // namespace

void put_be16(std::vector<std::uint8_t>& data, std::size_t offset,
              std::uint16_t value) {
    data[offset] = static_cast<std::uint8_t>((value >> 8) & 0xFFu);
    data[offset + 1] = static_cast<std::uint8_t>(value & 0xFFu);
}

void put_be32(std::vector<std::uint8_t>& data, std::size_t offset,
              std::uint32_t value) {
    put_be16(data, offset, static_cast<std::uint16_t>((value >> 16) & 0xFFFFu));
    put_be16(data, offset + 2, static_cast<std::uint16_t>(value & 0xFFFFu));
}

bool MemoryImage::read_at(std::uint64_t offset, void* data, std::size_t length,
                          std::string& error) const {
    if (offset > bytes_.size() || length > bytes_.size() - offset) {
        error = "Lectura fuera de la imagen de prueba.";
        return false;
    }
    std::memcpy(data, bytes_.data() + offset, length);
    return true;
}

void MemoryImage::write_at(std::uint64_t offset, const void* data,
                           std::size_t length) {
    if (offset >= bytes_.size()) {
        return;
    }
    const std::size_t take = std::min<std::size_t>(length, bytes_.size() - offset);
    std::memcpy(bytes_.data() + offset, data, take);
}

bool MemoryImage::save(const std::string& path, std::string& error) const {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        error = "No se pudo escribir la imagen de prueba.";
        return false;
    }
    output.write(reinterpret_cast<const char*>(bytes_.data()),
                 static_cast<std::streamsize>(bytes_.size()));
    if (!output) {
        error = "No se pudo completar la imagen de prueba.";
        return false;
    }
    return true;
}

bool build_iso(MemoryImage& image, const IsoFixtureOptions& options,
               std::string& error) {
    image = MemoryImage(kTotalSectors * kSector);

    write_sector(image, 16,
                 make_descriptor(1, options.label, false, options.rock_ridge,
                                 kRootLba));
    if (options.joliet) {
        write_sector(image, 17,
                     make_descriptor(2, options.label, true, false,
                                     kSvdRootLba));
    }

    if (options.bios || options.uefi) {
        std::vector<std::uint8_t> boot(kSector, 0);
        boot[0] = 0;
        std::memcpy(boot.data() + 1, "CD001", 5);
        boot[6] = 1;
        std::memcpy(boot.data() + 8, "EL TORITO SPECIFICATION", 23);
        put_le32(boot.data() + 71, kCatalogLba);
        put_le32(boot.data() + 75, kCatalogLba);
        write_sector(image, 18, boot);
        write_sector(image, 20, make_catalog(options));
        write_sector(image, 21,
                     std::vector<std::uint8_t>(kSector, 0xAA));
    }

    std::vector<std::uint8_t> terminator(kSector, 0);
    terminator[0] = 255;
    std::memcpy(terminator.data() + 1, "CD001", 5);
    terminator[6] = 1;
    write_sector(image, 19, terminator);

    struct Tree {
        std::vector<std::uint8_t> root;
        std::vector<std::uint8_t> efi;
        std::vector<std::uint8_t> boot;
        std::vector<std::uint8_t> isolinux;
    };

    const auto build_tree = [&](bool joliet, std::uint32_t root_lba,
                                std::uint32_t efi_lba,
                                std::uint32_t boot_lba,
                                std::uint32_t isolinux_lba) {
        Tree tree;
        const bool rock_ridge = options.rock_ridge && !joliet;
        const auto name = [joliet](const std::string& text) {
            return joliet ? lower(text) : text;
        };

        append(tree.root,
               make_record(efi_lba, static_cast<std::uint32_t>(kSector), true,
                           name("EFI"), joliet, rock_ridge));
        append(tree.root,
               make_record(isolinux_lba, static_cast<std::uint32_t>(kSector),
                           true, name("ISOLINUX"), joliet, rock_ridge));
        append(tree.root, make_record(30, 64, false, name("README.TXT"), joliet,
                                      rock_ridge));
        append(tree.root, make_record(31, 128, false, name("KERNEL"), joliet,
                                      rock_ridge));
        if (options.duplicate) {
            append(tree.root, make_record(36, 64, false, name("README.TXT"),
                                          joliet, rock_ridge));
        }
        if (options.invalid_path) {
            append(tree.root, make_record(37, 64, false, name("../ESCAPE.TXT"),
                                          joliet, rock_ridge));
        }
        if (options.cycle) {
            append(tree.root,
                   make_record(root_lba, static_cast<std::uint32_t>(kSector),
                               true, name("LOOP"), joliet, rock_ridge));
        }

        append(tree.efi,
               make_record(boot_lba, static_cast<std::uint32_t>(kSector), true,
                           name("BOOT"), joliet, rock_ridge));
        if (options.visible_efi) {
            append(tree.boot, make_record(32, 512, false, name("BOOTX64.EFI"),
                                          joliet, rock_ridge));
        }
        if (options.visible_bios) {
            append(tree.isolinux,
                   make_record(33, static_cast<std::uint32_t>(kSector), false,
                               name("ISOLINUX.BIN"), joliet, rock_ridge));
        }
        append(tree.isolinux, make_record(34, 128, false, name("ISOLINUX.CFG"),
                                          joliet, rock_ridge));
        append(tree.isolinux, make_record(35, 256, false, name("MODULE.C32"),
                                          joliet, rock_ridge));
        return tree;
    };

    const Tree primary =
        build_tree(false, kRootLba, kEfiLba, kBootLba, kIsolinuxLba);
    write_sector(image, kRootLba, primary.root);
    write_sector(image, kEfiLba, primary.efi);
    write_sector(image, kBootLba, primary.boot);
    write_sector(image, kIsolinuxLba, primary.isolinux);

    if (options.joliet) {
        const Tree supplementary = build_tree(true, kSvdRootLba, kSvdEfiLba,
                                              kSvdBootLba, kSvdIsolinuxLba);
        write_sector(image, kSvdRootLba, supplementary.root);
        write_sector(image, kSvdEfiLba, supplementary.efi);
        write_sector(image, kSvdBootLba, supplementary.boot);
        write_sector(image, kSvdIsolinuxLba, supplementary.isolinux);
    }

    error.clear();
    return true;
}

} // namespace booteable::test
