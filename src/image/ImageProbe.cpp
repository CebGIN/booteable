#include "image/ImageProbe.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <vector>

#include "core/Bytes.hpp"
#include "iso/ElTorito.hpp"
#include "iso/Iso9660.hpp"

namespace booteable {
namespace {

constexpr std::uint32_t kIsoSector = 2048;
constexpr std::uint64_t kUdfSectors = 16;

bool find_signature(const std::uint8_t* data, std::size_t length,
                    const char* signature, std::size_t size) {
    if (length < size) {
        return false;
    }
    for (std::size_t index = 0; index + size <= length; ++index) {
        if (std::memcmp(data + index, signature, size) == 0) {
            return true;
        }
    }
    return false;
}

bool has_mbr(const std::vector<std::uint8_t>& sector) {
    if (sector.size() < 512 || sector[510] != 0x55 || sector[511] != 0xAA) {
        return false;
    }
    for (std::size_t index = 0; index < 4; ++index) {
        const std::uint8_t* entry = sector.data() + 446 + index * 16;
        if (entry[4] != 0 && read_le32(entry + 12) != 0) {
            return true;
        }
    }
    return false;
}

bool has_gpt(const ImageSource& source, std::uint32_t sector_size,
             std::string& error) {
    std::vector<std::uint8_t> header(8);
    error.clear();
    if (source.size() < sector_size + header.size()) {
        return false;
    }
    if (!source.read_at(sector_size, header.data(), header.size(), error)) {
        return false;
    }
    return std::memcmp(header.data(), "EFI PART", 8) == 0;
}

std::string lower_case(const std::string& value) {
    std::string result = value;
    std::transform(result.begin(), result.end(), result.begin(),
                   [](unsigned char character) {
                       return static_cast<char>(std::tolower(character));
                   });
    return result;
}

bool is_efi_loader(const std::string& path) {
    return path == "efi/boot/bootx64.efi";
}

bool is_bios_loader(const std::string& path) {
    return path == "isolinux/isolinux.bin" ||
           path == "boot/isolinux/isolinux.bin" ||
           path == "syslinux/syslinux.bin";
}

bool is_bios_config(const std::string& path) {
    return path == "isolinux/isolinux.cfg" ||
           path == "boot/isolinux/isolinux.cfg" ||
           path == "syslinux/syslinux.cfg" || path == "syslinux.cfg";
}

bool has_udf_signature(const ImageSource& source, std::string& error) {
    const std::uint64_t available = std::min<std::uint64_t>(
        source.size(), 17ull * kUdfSectors * kIsoSector);
    std::vector<std::uint8_t> block(kIsoSector);
    for (std::uint64_t lba = 16; lba * kIsoSector < available; ++lba) {
        const std::uint64_t offset = lba * kIsoSector;
        if (!source.read_at(offset, block.data(), block.size(), error)) {
            return false;
        }
        if (find_signature(block.data(), block.size(), "BEA01", 5) ||
            find_signature(block.data(), block.size(), "NSR02", 5) ||
            find_signature(block.data(), block.size(), "NSR03", 5) ||
            find_signature(block.data(), block.size(), "TEA01", 5)) {
            return true;
        }
    }
    return false;
}

} // namespace

bool ImageProbe::probe(const ImageSource& source, ImageInfo& info,
                       std::vector<MediaFile>& files, std::string& error) const {
    error.clear();
    info = ImageInfo{};
    files.clear();

    if (source.size() < 512) {
        error = "La imagen es demasiado pequeña para inspeccionarse.";
        return false;
    }

    std::string read_error;
    std::vector<std::uint8_t> mbr(512);
    if (!source.read_at(0, mbr.data(), mbr.size(), read_error)) {
        error = "Sector 0: " + read_error;
        return false;
    }
    const bool mbr_found = has_mbr(mbr);

    bool gpt_found = has_gpt(source, kMinLogicalSector, read_error);
    std::uint32_t gpt_sector = kMinLogicalSector;
    if (!gpt_found) {
        gpt_found = has_gpt(source, kMaxLogicalSector, read_error);
        gpt_sector = kMaxLogicalSector;
    }

    info.size_bytes = source.size();
    info.sector_size = gpt_found ? gpt_sector : kMinLogicalSector;
    info.detected_scheme = gpt_found ? PartitionScheme::Gpt : PartitionScheme::Mbr;
    info.requires_exact_size = gpt_found;

    Iso9660 iso;
    if (!iso.parse(source, read_error)) {
        info.warnings.push_back("ISO9660: " + read_error);
    }
    const IsoInfo& iso_info = iso.info();
    if (iso_info.present) {
        info.has_iso9660 = true;
        info.has_joliet = iso_info.joliet;
        info.has_rock_ridge = iso_info.rock_ridge;
        info.volume_label = iso_info.volume_label;
        for (const IsoEntry& entry : iso_info.files) {
            files.push_back(MediaFile{entry.path, entry.size_bytes, entry.offset,
                                      {}});
        }
        for (const std::string& warning : iso_info.warnings) {
            info.warnings.push_back(warning);
        }
    }

    read_error.clear();
    if (!has_udf_signature(source, read_error)) {
        if (!read_error.empty() && iso_info.present) {
            info.warnings.push_back("No se pudo buscar la firma UDF: " +
                                    read_error);
        }
    } else {
        info.has_udf = true;
        info.warnings.push_back(
            "Se detectó una firma UDF; la extracción UDF no está soportada.");
    }

    if (iso_info.present && iso_info.boot_catalog_lba != 0) {
        ElTorito catalog;
        if (!catalog.parse(source, iso_info.boot_catalog_lba, read_error)) {
            info.warnings.push_back("El Torito: " + read_error);
        } else {
            for (const ElToritoEntry& entry : catalog.info().entries) {
                if (entry.platform == ElToritoPlatform::Bios) {
                    info.boot |= BootSupport::Bios;
                } else if (entry.platform == ElToritoPlatform::Uefi) {
                    info.boot |= BootSupport::Uefi;
                }
            }
            for (const std::string& warning : catalog.info().warnings) {
                info.warnings.push_back(warning);
            }
        }
    }

    bool bios_binary = false;
    bool bios_config = false;
    for (const MediaFile& file : files) {
        const std::string path = lower_case(file.path);
        if (is_efi_loader(path)) {
            if (info.efi_loader_path.empty()) {
                info.efi_loader_path = file.path;
            }
            info.boot |= BootSupport::Uefi;
        }
        if (is_bios_loader(path)) {
            if (info.bios_loader_path.empty()) {
                info.bios_loader_path = file.path;
            }
            bios_binary = true;
        } else if (is_bios_config(path)) {
            if (info.bios_loader_path.empty()) {
                info.bios_loader_path = file.path;
            }
            bios_config = true;
        }
    }
    // Para extraer a FAT no hace falta copiar isolinux.bin: el medio instala
    // SYSLINUX y reutiliza la configuración visible. Por eso la presencia de
    // isolinux.cfg/syslinux.cfg también declara soporte BIOS.
    if (bios_binary || bios_config) {
        info.boot |= BootSupport::Bios;
    }

    if (iso_info.present) {
        info.kind = (mbr_found || gpt_found) ? ImageKind::IsoHybrid
                                             : ImageKind::Iso9660;
        info.hybrid = mbr_found || gpt_found;
        if (has_boot(info.boot, BootSupport::Uefi) &&
            info.efi_loader_path.empty()) {
            info.warnings.push_back(
                "El cargador UEFI solo aparece en El Torito; usá escritura en "
                "bruto.");
        }
        if (has_boot(info.boot, BootSupport::Bios) &&
            !bios_binary && !bios_config) {
            info.warnings.push_back(
                "La ISO no incluye isolinux/syslinux instalable en FAT; usá "
                "escritura en bruto.");
        }
        if (info.boot == BootSupport::None) {
            info.warnings.push_back(
                "La ISO no declara arranque BIOS ni UEFI.");
        }
    } else if (gpt_found) {
        info.kind = ImageKind::RawGpt;
        info.warnings.push_back(
            "La imagen GPT exige un destino del mismo tamaño.");
    } else if (mbr_found) {
        info.kind = ImageKind::RawMbr;
    } else if (info.has_udf) {
        info.kind = ImageKind::Udf;
    } else {
        info.kind = ImageKind::Unknown;
        info.warnings.push_back(
            "No se reconoce el formato de la imagen; se permite escritura en "
            "bruto.");
    }

    return true;
}

} // namespace booteable
