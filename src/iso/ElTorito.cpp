#include "iso/ElTorito.hpp"

#include <cstring>
#include <vector>

#include "core/Bytes.hpp"

namespace booteable {
namespace {

constexpr std::uint64_t kSectorBytes = 2048;
constexpr std::size_t kEntryBytes = 32;
constexpr std::size_t kMaxEntries = 64;

ElToritoPlatform platform_of(std::uint8_t value) {
    if (value == 0x00) {
        return ElToritoPlatform::Bios;
    }
    if (value == 0xEF) {
        return ElToritoPlatform::Uefi;
    }
    return ElToritoPlatform::Other;
}

bool checksum_valid(const std::uint8_t* data) {
    std::uint32_t sum = 0;
    for (std::size_t index = 0; index < kEntryBytes; index += 2) {
        sum += read_le16(data + index);
    }
    return (sum & 0xFFFFu) == 0;
}

} // namespace

bool ElTorito::parse(const ImageSource& source, std::uint64_t catalog_lba,
                     std::string& error) {
    error.clear();
    info_ = ElToritoInfo{};

    if (catalog_lba == 0) {
        error = "La ISO no declara un catálogo El Torito.";
        return false;
    }
    if (catalog_lba >= source.size() / kSectorBytes) {
        error = "El catálogo El Torito está fuera de la imagen.";
        return false;
    }

    std::vector<std::uint8_t> catalog(kSectorBytes);
    if (!source.read_at(catalog_lba * kSectorBytes, catalog.data(),
                        catalog.size(), error)) {
        error = "Catálogo El Torito: " + error;
        return false;
    }

    // Estructura de la entrada de validación: ID 0x01, plataforma, reservado,
    // cadena de 24 bytes, checksum en 28-29 y la firma 0x55/0xAA en 30-31.
    const std::uint8_t* validation = catalog.data();
    if (validation[0] != 1 || validation[30] != 0x55 ||
        validation[31] != 0xAA) {
        error = "La entrada de validación El Torito no es válida.";
        return false;
    }
    if (!checksum_valid(validation)) {
        error = "El checksum de la entrada de validación El Torito no coincide.";
        return false;
    }

    info_.present = true;
    info_.catalog_lba = catalog_lba;
    ElToritoPlatform platform = platform_of(validation[1]);
    std::size_t remaining = 0;

    for (std::size_t offset = kEntryBytes;
         offset + kEntryBytes <= catalog.size(); offset += kEntryBytes) {
        if (info_.entries.size() >= kMaxEntries) {
            info_.warnings.push_back(
                "El catálogo El Torito tiene más entradas de las soportadas.");
            break;
        }
        const std::uint8_t* entry = catalog.data() + offset;
        if (remaining > 0) {
            --remaining;
        } else if (entry[0] == 0x90 || entry[0] == 0x91 ||
                   entry[0] == 0x92) {
            platform = platform_of(entry[1]);
            remaining = read_le16(entry + 2);
            continue;
        }

        if (entry[0] == 0x88) {
            ElToritoEntry boot;
            boot.platform = platform;
            boot.media_type = entry[1];
            boot.image_lba = read_le32(entry + 6);
            boot.sector_count = read_le16(entry + 10);
            info_.entries.push_back(boot);
        }
    }

    if (info_.entries.empty()) {
        info_.warnings.push_back(
            "El catálogo El Torito no tiene entradas arrancables.");
    }
    return true;
}

} // namespace booteable
