#include "boot/SyslinuxBoot.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#include "EmbeddedSyslinux.hpp"
#include "boot/BootProvisioner.hpp"
#include "core/Bytes.hpp"
#include "image/ImageFile.hpp"

namespace booteable {
namespace {

constexpr std::uint32_t kLdlinuxMagic = 0x3EB202FEu;
constexpr std::uint16_t kSyslinuxAdvSectors = 2;
constexpr std::size_t kSectorBytes = 512;

std::string lower_ascii(const std::string& text) {
    std::string result = text;
    std::transform(result.begin(), result.end(), result.begin(),
                   [](unsigned char character) {
                       return static_cast<char>(std::tolower(character));
                   });
    return result;
}

bool starts_with(const std::string& text, const std::string& prefix) {
    return text.size() >= prefix.size() &&
           text.compare(0, prefix.size(), prefix) == 0;
}

bool is_boot_dir(const std::string& path) {
    const std::string lower = lower_ascii(path);
    return starts_with(lower, "isolinux/") || starts_with(lower, "syslinux/") ||
           starts_with(lower, "boot/isolinux/");
}

std::string base_name(const std::string& path) {
    const std::size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

const BootInput* find_input(const std::vector<BootInput>& inputs,
                            const std::string& path) {
    const std::string wanted = lower_ascii(path);
    for (const BootInput& input : inputs) {
        if (lower_ascii(input.path) == wanted) {
            return &input;
        }
    }
    return nullptr;
}

bool add_unique(BootPlan& plan, BootFile file, std::string& error) {
    const std::string lower = lower_ascii(file.path);
    for (const BootFile& existing : plan.files) {
        if (lower_ascii(existing.path) == lower) {
            if (existing.size_bytes == file.size_bytes &&
                existing.source_offset == file.source_offset &&
                existing.source_path == file.source_path &&
                existing.data == file.data) {
                return true;
            }
            error = "El plan de arranque tiene dos archivos con la misma ruta: " +
                    file.path;
            return false;
        }
    }
    plan.files.push_back(std::move(file));
    return true;
}

bool has_file(const BootPlan& plan, const std::string& path) {
    const std::string lower = lower_ascii(path);
    for (const BootFile& file : plan.files) {
        if (lower_ascii(file.path) == lower) {
            return true;
        }
    }
    return false;
}

bool read_source(const BootInput& input, std::string& out, std::string& error) {
    std::ifstream stream(input.source_path, std::ios::binary);
    if (!stream) {
        error = "No se pudo abrir '" + input.source_path.string() + "'.";
        return false;
    }
    stream.seekg(static_cast<std::streamoff>(input.source_offset),
                 std::ios::beg);
    if (!stream) {
        error = "No se pudo posicionar '" + input.source_path.string() + "'.";
        return false;
    }
    const std::uint64_t size =
        input.size_bytes == 0
            ? static_cast<std::uint64_t>(std::filesystem::file_size(
                  input.source_path)) -
                  input.source_offset
            : input.size_bytes;
    out.resize(static_cast<std::size_t>(size));
    stream.read(out.data(), static_cast<std::streamsize>(size));
    if (stream.gcount() != static_cast<std::streamsize>(size)) {
        error = "La lectura de '" + input.source_path.string() +
                "' quedó incompleta.";
        return false;
    }
    return true;
}

void replace_all_ci(std::string& text, const std::string& from,
                    const std::string& to) {
    if (from.empty()) {
        return;
    }
    const std::string lower_from = lower_ascii(from);
    std::string result;
    std::size_t position = 0;
    while (position < text.size()) {
        const std::string window =
            lower_ascii(text.substr(position, from.size()));
        if (window == lower_from) {
            result += to;
            position += from.size();
        } else {
            result += text[position++];
        }
    }
    text = result;
}

void adapt_config(std::string& config) {
    // La ISO usa /isolinux/ para sus módulos; en el medio se copian al raíz.
    for (const char* prefix :
         {"/isolinux/", "isolinux/", "/syslinux/", "syslinux/"}) {
        replace_all_ci(config, prefix, "");
    }
}

struct PatchLayout {
    std::size_t magic = 0;
    std::size_t data_sectors = 0;
    std::size_t adv_sectors = 0;
    std::size_t dwords = 0;
    std::size_t checksum = 0;
    std::size_t epa = 0;
    std::uint16_t advptr = 0;
    std::uint16_t secptr = 0;
    std::uint16_t secptr_count = 0;
    std::uint16_t sect1ptr0 = 0;
    std::uint16_t sect1ptr1 = 0;
};

bool read_patch_layout(const std::vector<std::uint8_t>& base, PatchLayout& out,
                       std::string& error) {
    if (base.size() < 32) {
        error = "La plantilla de ldlinux.sys es demasiado pequeña.";
        return false;
    }
    bool found = false;
    for (std::size_t offset = 0; offset + 4 <= base.size(); offset += 4) {
        if (read_le32(base.data() + offset) == kLdlinuxMagic) {
            out.magic = offset;
            found = true;
            break;
        }
    }
    if (!found) {
        error = "La plantilla de ldlinux.sys no tiene la firma esperada.";
        return false;
    }
    if (out.magic + 24 > base.size()) {
        error = "La plantilla de ldlinux.sys está truncada.";
        return false;
    }
    out.data_sectors = out.magic + 8;
    out.adv_sectors = out.magic + 10;
    out.dwords = out.magic + 12;
    out.checksum = out.magic + 16;
    const std::uint16_t epa_offset =
        read_le16(base.data() + out.magic + 22);
    // El campo guarda el offset absoluto del área extendida dentro del archivo.
    out.epa = epa_offset;
    if (out.epa + 20 > base.size()) {
        error = "El área de parches de ldlinux.sys está fuera de rango.";
        return false;
    }
    out.advptr = read_le16(base.data() + out.epa + 0);
    out.secptr = read_le16(base.data() + out.epa + 10);
    out.secptr_count = read_le16(base.data() + out.epa + 12);
    out.sect1ptr0 = read_le16(base.data() + out.epa + 14);
    out.sect1ptr1 = read_le16(base.data() + out.epa + 16);

    const std::size_t extents_end =
        out.secptr + static_cast<std::size_t>(out.secptr_count) * 10;
    const std::size_t adv_end =
        out.advptr + static_cast<std::size_t>(kSyslinuxAdvSectors) * 8;
    const std::size_t sect1_end0 =
        static_cast<std::size_t>(out.sect1ptr0) + 4;
    const std::size_t sect1_end1 =
        static_cast<std::size_t>(out.sect1ptr1) + 4;
    if (extents_end > base.size() || adv_end > base.size() ||
        sect1_end0 > kSectorBytes || sect1_end1 > kSectorBytes) {
        error = "La plantilla de ldlinux.sys declara offsets inválidos.";
        return false;
    }
    return true;
}

} // namespace

bool patch_syslinux_ldlinux(const std::vector<std::uint8_t>& base,
                            std::uint64_t first_sector,
                            std::vector<std::uint8_t>& out, std::string& error) {
    out = base;
    PatchLayout layout;
    if (!read_patch_layout(out, layout, error)) {
        return false;
    }
    const std::uint64_t sectors = (out.size() + kSectorBytes - 1) / kSectorBytes;
    if (sectors < 3) {
        error = "ldlinux.sys es demasiado pequeño para el mapa de sectores.";
        return false;
    }
    const std::uint16_t data_sectors =
        static_cast<std::uint16_t>(sectors - kSyslinuxAdvSectors);
    const std::uint32_t dwords =
        static_cast<std::uint32_t>(data_sectors * (kSectorBytes / 4));
    if (sectors - 1 - kSyslinuxAdvSectors > layout.secptr_count) {
        error = "ldlinux.sys necesita más extensiones de las que admite.";
        return false;
    }

    put_le16(out.data() + layout.data_sectors, data_sectors);
    put_le16(out.data() + layout.adv_sectors, kSyslinuxAdvSectors);
    put_le32(out.data() + layout.dwords, dwords);
    put_le32(out.data() + layout.checksum, 0);

    std::memset(out.data() + layout.secptr, 0,
                static_cast<std::size_t>(layout.secptr_count) * 10);
    // Los datos ocupan los sectores 1..sectors-3; son contiguos.
    const std::uint64_t extent_sectors = sectors - 1 - kSyslinuxAdvSectors;
    put_le64(out.data() + layout.secptr, first_sector + 1);
    put_le16(out.data() + layout.secptr + 8,
             static_cast<std::uint16_t>(extent_sectors));

    put_le64(out.data() + layout.advptr, first_sector + sectors - 2);
    put_le64(out.data() + layout.advptr + 8, first_sector + sectors - 1);

    std::uint32_t sum = 0;
    for (std::uint32_t index = 0; index < dwords; ++index) {
        sum += read_le32(out.data() + static_cast<std::size_t>(index) * 4);
    }
    const std::uint32_t checksum = kLdlinuxMagic - sum;
    put_le32(out.data() + layout.checksum, checksum);
    return true;
}

bool patch_syslinux_vbr(const std::vector<std::uint8_t>& bpb_sector,
                        const std::vector<std::uint8_t>& vbr_code,
                        const std::vector<std::uint8_t>& ldlinux_base,
                        std::uint64_t first_sector,
                        std::vector<std::uint8_t>& out, std::string& error) {
    if (bpb_sector.size() < kSectorBytes) {
        error = "El sector de arranque del volumen es demasiado pequeño.";
        return false;
    }
    if (vbr_code.size() != kSectorBytes - kSyslinuxVbrCodeOffset) {
        error = "El código de ldlinux.bss no tiene el tamaño esperado.";
        return false;
    }
    PatchLayout layout;
    if (!read_patch_layout(ldlinux_base, layout, error)) {
        return false;
    }

    out = bpb_sector;
    out[0] = 0xEB;
    out[1] = 0x58;
    out[2] = 0x90;
    std::memcpy(out.data() + 3, "SYSLINUX", 8);
    std::memcpy(out.data() + kSyslinuxVbrCodeOffset, vbr_code.data(),
                vbr_code.size());
    put_le32(out.data() + layout.sect1ptr0,
             static_cast<std::uint32_t>(first_sector));
    put_le32(out.data() + layout.sect1ptr1,
             static_cast<std::uint32_t>(first_sector >> 32));
    out[510] = 0x55;
    out[511] = 0xAA;
    return true;
}

bool verify_syslinux_install(const std::filesystem::path& image,
                             std::uint64_t partition_lba,
                             const std::vector<std::uint8_t>& mbr_code,
                             const std::vector<std::uint8_t>& vbr_code,
                             const std::vector<std::uint8_t>& ldlinux_base,
                             std::uint64_t first_sector, std::string& error) {
    PatchLayout layout;
    if (!read_patch_layout(ldlinux_base, layout, error)) {
        return false;
    }

    ImageFile file;
    if (!file.open_read(image, error)) {
        return false;
    }

    std::vector<std::uint8_t> mbr(kSectorBytes, 0);
    if (!file.read_at(0, mbr.data(), mbr.size(), error)) {
        return false;
    }
    if (mbr[510] != 0x55 || mbr[511] != 0xAA) {
        error = "El MBR no tiene la firma 0x55AA.";
        return false;
    }
    const std::size_t code_bytes =
        std::min<std::size_t>(mbr_code.size(), kSyslinuxMbrCodeBytes);
    if (code_bytes > 0 &&
        std::memcmp(mbr.data(), mbr_code.data(), code_bytes) != 0) {
        error = "El MBR no contiene el código de SYSLINUX.";
        return false;
    }
    if (mbr[446] != 0x80) {
        error = "La partición de arranque del MBR no está activa.";
        return false;
    }
    if (mbr[450] == 0) {
        error = "El MBR no declara un tipo de partición de arranque.";
        return false;
    }

    std::vector<std::uint8_t> vbr(kSectorBytes, 0);
    if (!file.read_at(partition_lba * kSectorBytes, vbr.data(), vbr.size(),
                      error)) {
        return false;
    }
    if (vbr[0] != 0xEB || vbr[1] != 0x58 || vbr[2] != 0x90 ||
        std::memcmp(vbr.data() + 3, "SYSLINUX", 8) != 0) {
        error = "El boot sector del volumen no tiene la firma de SYSLINUX.";
        return false;
    }
    if (vbr[510] != 0x55 || vbr[511] != 0xAA) {
        error = "El boot sector del volumen no tiene la firma 0x55AA.";
        return false;
    }
    if (vbr_code.size() != kSectorBytes - kSyslinuxVbrCodeOffset) {
        error = "El código de ldlinux.bss no tiene el tamaño esperado.";
        return false;
    }
    // El código del boot sector debe coincidir salvo los punteros al primer
    // sector, que se escriben después de copiarlo.
    for (std::size_t index = 0; index < vbr_code.size(); ++index) {
        const std::size_t offset = kSyslinuxVbrCodeOffset + index;
        const std::size_t sect1_begin0 =
            static_cast<std::size_t>(layout.sect1ptr0);
        const std::size_t sect1_begin1 =
            static_cast<std::size_t>(layout.sect1ptr1);
        if (offset >= sect1_begin0 && offset < sect1_begin0 + 4) {
            continue;
        }
        if (offset >= sect1_begin1 && offset < sect1_begin1 + 4) {
            continue;
        }
        if (vbr[offset] != vbr_code[index]) {
            error = "El boot sector del volumen no conserva el código de "
                    "SYSLINUX.";
            return false;
        }
    }
    if (read_le32(vbr.data() + layout.sect1ptr0) !=
            static_cast<std::uint32_t>(first_sector) ||
        read_le32(vbr.data() + layout.sect1ptr1) !=
            static_cast<std::uint32_t>(first_sector >> 32)) {
        error = "El boot sector no apunta al primer sector de ldlinux.sys.";
        return false;
    }

    return true;
}

BootPlan plan_syslinux_boot(const BootRequest& request) {
    BootPlan plan;
    if (request.config.target != FirmwareTarget::Bios) {
        plan.error = "El destino elegido no es BIOS.";
        return plan;
    }
    if (request.config.scheme != PartitionScheme::Mbr) {
        plan.error = "BIOS + GPT no está soportado; elegí MBR.";
        return plan;
    }
    if (request.config.device.logical_sector != 512) {
        plan.error = "SYSLINUX solo se admite con sectores lógicos de 512 B.";
        return plan;
    }

    const BootInput* config = nullptr;
    if (!request.bios_config_path.empty()) {
        config = find_input(request.available, request.bios_config_path);
        if (config == nullptr) {
            plan.error =
                "No se encontró la configuración BIOS indicada en la ISO.";
            return plan;
        }
    } else {
        for (const char* candidate :
             {"isolinux/isolinux.cfg", "boot/isolinux/isolinux.cfg",
              "syslinux/syslinux.cfg", "syslinux.cfg"}) {
            config = find_input(request.available, candidate);
            if (config != nullptr) {
                break;
            }
        }
        if (config == nullptr) {
            plan.error =
                "La ISO no incluye una configuración BIOS visible "
                "(isolinux.cfg o syslinux.cfg).";
            return plan;
        }
    }

    std::string config_text;
    if (!read_source(*config, config_text, plan.error)) {
        return plan;
    }
    adapt_config(config_text);
    BootFile cfg_file;
    cfg_file.path = "syslinux.cfg";
    cfg_file.size_bytes = config_text.size();
    cfg_file.data.assign(config_text.begin(), config_text.end());
    if (!add_unique(plan, std::move(cfg_file), plan.error)) {
        return plan;
    }

    for (const BootInput& input : request.available) {
        if (&input == config || !is_boot_dir(input.path)) {
            continue;
        }
        const std::string name = base_name(input.path);
        const std::string lower = lower_ascii(name);
        if (lower == "isolinux.bin" || lower == "syslinux.bin" ||
            lower == "ldlinux.sys" || lower == "ldlinux.c32" ||
            lower == "isolinux.cfg" || lower == "syslinux.cfg" ||
            lower.empty()) {
            continue;
        }
        BootFile file;
        file.path = name;
        file.source_path = input.source_path;
        file.source_offset = input.source_offset;
        file.size_bytes = input.size_bytes;
        if (!add_unique(plan, std::move(file), plan.error)) {
            return plan;
        }
    }

    BootFile ldlinux;
    ldlinux.path = "ldlinux.sys";
    ldlinux.size_bytes = kSyslinuxLdlinuxSize;
    ldlinux.data.assign(kSyslinuxLdlinux,
                        kSyslinuxLdlinux + kSyslinuxLdlinuxSize);
    if (!add_unique(plan, std::move(ldlinux), plan.error)) {
        return plan;
    }

    BootFile c32;
    c32.path = "ldlinux.c32";
    c32.size_bytes = kSyslinuxLdlinuxC32Size;
    c32.data.assign(kSyslinuxLdlinuxC32,
                    kSyslinuxLdlinuxC32 + kSyslinuxLdlinuxC32Size);
    if (!add_unique(plan, std::move(c32), plan.error)) {
        return plan;
    }

    BootFile memdisk;
    memdisk.path = "memdisk";
    memdisk.size_bytes = kSyslinuxMemdiskSize;
    memdisk.data.assign(kSyslinuxMemdisk,
                        kSyslinuxMemdisk + kSyslinuxMemdiskSize);
    if (!has_file(plan, "memdisk") &&
        !add_unique(plan, std::move(memdisk), plan.error)) {
        return plan;
    }

    plan.patch.syslinux = true;
    plan.patch.mbr_code.assign(kSyslinuxMbr, kSyslinuxMbr + kSyslinuxMbrSize);
    plan.patch.vbr_code.assign(kSyslinuxVbr + kSyslinuxVbrCodeOffset,
                               kSyslinuxVbr + kSyslinuxVbrSize);
    plan.patch.ldlinux_template.assign(
        kSyslinuxLdlinux, kSyslinuxLdlinux + kSyslinuxLdlinuxSize);
    plan.patch.ldlinux_path = "ldlinux.sys";

    plan.ok = true;
    plan.syslinux = true;
    return plan;
}

} // namespace booteable
