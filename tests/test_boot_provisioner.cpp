#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include "EmbeddedSyslinux.hpp"
#include "TestHarness.hpp"
#include "boot/BootProvisioner.hpp"
#include "boot/SyslinuxBoot.hpp"
#include "boot/UefiBoot.hpp"
#include "core/Bytes.hpp"
#include "fs/FileTree.hpp"
#include "image/MediaImageBuilder.hpp"
#include "image/MediaVerifier.hpp"

namespace {

using booteable::BootInput;
using booteable::BootPlan;
using booteable::BootRequest;
using booteable::FileSystemKind;
using booteable::FirmwareTarget;
using booteable::MediaBuildRequest;
using booteable::MediaBuildResult;
using booteable::MediaConfig;
using booteable::MediaVerifier;
using booteable::PartitionScheme;

std::filesystem::path work_dir() {
    const std::filesystem::path dir =
        std::filesystem::temp_directory_path() / "booteable-wp12-tests";
    std::filesystem::create_directories(dir);
    return dir;
}

std::filesystem::path unique_path(const std::string& name) {
    static int counter = 0;
    ++counter;
    return work_dir() / (std::to_string(counter) + "-" + name);
}

void write_file(const std::filesystem::path& path,
                const std::vector<std::uint8_t>& data) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(data.data()),
              static_cast<std::streamsize>(data.size()));
}

std::vector<std::uint8_t> read_file(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::vector<std::uint8_t> data;
    char buffer[65536];
    while (in) {
        in.read(buffer, sizeof(buffer));
        const std::streamsize count = in.gcount();
        if (count > 0) {
            data.insert(data.end(),
                        reinterpret_cast<std::uint8_t*>(buffer),
                        reinterpret_cast<std::uint8_t*>(buffer) + count);
        }
    }
    return data;
}

std::vector<std::uint8_t> make_pe(std::size_t size) {
    std::vector<std::uint8_t> data(size, 0x90);
    data[0] = 'M';
    data[1] = 'Z';
    return data;
}

MediaConfig make_config(PartitionScheme scheme, FirmwareTarget target,
                        FileSystemKind fs) {
    MediaConfig config;
    config.device.size_bytes = 64 * booteable::kMib;
    config.device.logical_sector = 512;
    config.scheme = scheme;
    config.target = target;
    config.fs = fs;
    config.format.volume_label = "BOOTEABLE";
    config.mode = booteable::PrepMode::Builtin;
    return config;
}

const booteable::BootFile* find_plan_file(const BootPlan& plan,
                                          const std::string& path) {
    for (const booteable::BootFile& file : plan.files) {
        if (file.path == path) {
            return &file;
        }
    }
    return nullptr;
}

std::uint32_t magic_in(const std::vector<std::uint8_t>& data) {
    for (std::size_t offset = 0; offset + 4 <= data.size(); offset += 4) {
        if (booteable::read_le32(data.data() + offset) == 0x3EB202FEu) {
            return static_cast<std::uint32_t>(offset);
        }
    }
    return 0xFFFFFFFFu;
}

} // namespace

void run_boot_provisioner_tests() {
    // --- UEFI: copia el cargador al camino canónico y el resto del árbol ----
    const std::filesystem::path efi_path = unique_path("BOOTX64.EFI");
    const std::filesystem::path grub_path = unique_path("grub.cfg");
    const std::filesystem::path doc_path = unique_path("LEEME.TXT");
    write_file(efi_path, make_pe(2048));
    write_file(grub_path,
               std::vector<std::uint8_t>(64, static_cast<std::uint8_t>('g')));
    write_file(doc_path,
               std::vector<std::uint8_t>(32, static_cast<std::uint8_t>('d')));

    std::vector<BootInput> iso_tree = {
        BootInput{"EFI/BOOT/BOOTX64.EFI", efi_path, 0, 0},
        BootInput{"EFI/BOOT/grub.cfg", grub_path, 0, 0},
        BootInput{"LEEME.TXT", doc_path, 0, 0},
    };

    {
        BootRequest request;
        request.config =
            make_config(PartitionScheme::Gpt, FirmwareTarget::Uefi,
                        FileSystemKind::Fat32);
        request.available = iso_tree;

        const BootPlan plan = booteable::plan_boot(request);
        CHECK(plan.ok);
        CHECK(plan.uefi);
        CHECK(!plan.syslinux);
        CHECK(plan.error.empty());
        CHECK_EQ(plan.files.size(), std::size_t{2});
        const booteable::BootFile* loader =
            find_plan_file(plan, "EFI/BOOT/BOOTX64.EFI");
        CHECK(loader != nullptr);
        if (loader != nullptr) {
            CHECK(loader->source_path == efi_path);
            CHECK(loader->source_offset == 0);
        }
        CHECK(find_plan_file(plan, "EFI/BOOT/grub.cfg") != nullptr);
        CHECK(find_plan_file(plan, "LEEME.TXT") == nullptr);
    }

    // --- UEFI sin cargador: se rechaza antes de escribir ----------------
    {
        BootRequest request;
        request.config =
            make_config(PartitionScheme::Mbr, FirmwareTarget::Uefi,
                        FileSystemKind::Fat32);
        request.available = {
            BootInput{"EFI/BOOT/grub.cfg", grub_path, 0, 0},
            BootInput{"LEEME.TXT", doc_path, 0, 0},
        };

        const BootPlan plan = booteable::plan_boot(request);
        CHECK(!plan.ok);
        CHECK(!plan.error.empty());
        CHECK(plan.files.empty());

        MediaBuildRequest media;
        media.output = unique_path("sin-cargador.img");
        std::filesystem::remove(media.output);
        media.config = request.config;
        media.boot = plan;
        const MediaBuildResult result = booteable::build_media_image(media);
        CHECK(!result.ok);
        CHECK(!std::filesystem::exists(media.output));
    }

    // --- UEFI con un PE inválido -----------------------------------------
    const std::filesystem::path fake_efi = unique_path("fake.EFI");
    write_file(fake_efi,
               std::vector<std::uint8_t>(1024, static_cast<std::uint8_t>(0)));
    {
        BootRequest request;
        request.config =
            make_config(PartitionScheme::Gpt, FirmwareTarget::Uefi,
                        FileSystemKind::Fat32);
        request.available = {BootInput{"EFI/BOOT/BOOTX64.EFI", fake_efi, 0, 0}};
        const BootPlan plan = booteable::plan_boot(request);
        CHECK(!plan.ok);
        CHECK(!plan.error.empty());
    }

    // --- BIOS: configuración, módulos y núcleo embebido --------------------
    const std::filesystem::path cfg_path = unique_path("isolinux.cfg");
    const std::filesystem::path module_path = unique_path("memdisk");
    const std::vector<std::uint8_t> config_bytes = {
        'D', 'E', 'F', 'A', 'U', 'L', 'T', ' ', 'b', 'o', 'o', 't', '\n',
        'L', 'A', 'B', 'E', 'L', ' ', 'b', 'o', 'o', 't', '\n',
        ' ', ' ', 'K', 'E', 'R', 'N', 'E', 'L', ' ', '/', 'i', 's', 'o',
        'l', 'i', 'n', 'u', 'x', '/', 'm', 'e', 'm', 'd', 'i', 's', 'k',
        '\n'};
    write_file(cfg_path, config_bytes);
    write_file(module_path, std::vector<std::uint8_t>(1024, 0x11));

    {
        BootRequest request;
        request.config =
            make_config(PartitionScheme::Mbr, FirmwareTarget::Bios,
                        FileSystemKind::Fat16);
        request.available = {
            BootInput{"isolinux/isolinux.cfg", cfg_path, 0, 0},
            BootInput{"isolinux/memdisk", module_path, 0, 0},
            BootInput{"LEEME.TXT", doc_path, 0, 0},
        };

        const BootPlan plan = booteable::plan_boot(request);
        CHECK(plan.ok);
        CHECK(plan.syslinux);
        CHECK(!plan.uefi);
        CHECK(plan.patch.syslinux);
        CHECK_EQ(plan.patch.mbr_code.size(), std::size_t{440});
        CHECK_EQ(plan.patch.vbr_code.size(),
                 std::size_t{512 - booteable::kSyslinuxVbrCodeOffset});
        CHECK_EQ(plan.patch.ldlinux_template.size(),
                 static_cast<std::size_t>(booteable::kSyslinuxLdlinuxSize));

        const booteable::BootFile* cfg = find_plan_file(plan, "syslinux.cfg");
        CHECK(cfg != nullptr);
        if (cfg != nullptr) {
            const std::string text(cfg->data.begin(), cfg->data.end());
            CHECK(text.find("/isolinux/") == std::string::npos);
            CHECK(text.find("KERNEL memdisk") != std::string::npos);
        }
        CHECK(find_plan_file(plan, "ldlinux.sys") != nullptr);
        CHECK(find_plan_file(plan, "ldlinux.c32") != nullptr);
        CHECK(find_plan_file(plan, "memdisk") != nullptr);
        CHECK(find_plan_file(plan, "LEEME.TXT") == nullptr);

        // --- El medio BIOS se construye, verifica y arranca por estructura.
        MediaBuildRequest media;
        media.output = unique_path("bios-fat16.img");
        std::filesystem::remove(media.output);
        media.config = request.config;
        media.boot = plan;
        const MediaBuildResult result = booteable::build_media_image(media);
        CHECK(result.ok);
        CHECK(result.error.empty());
        if (!result.ok) {
            std::cerr << "Medio BIOS: " << result.error << '\n';
            std::filesystem::remove(efi_path);
            std::filesystem::remove(grub_path);
            std::filesystem::remove(doc_path);
            std::filesystem::remove(fake_efi);
            std::filesystem::remove(cfg_path);
            std::filesystem::remove(module_path);
            return;
        }
        CHECK(result.files.size() >= 4);

        const std::vector<std::uint8_t> bytes = read_file(media.output);
        CHECK_EQ(bytes[446], static_cast<std::uint8_t>(0x80));
        CHECK(std::equal(bytes.begin(), bytes.begin() + 440,
                         plan.patch.mbr_code.begin()));
        CHECK_EQ(bytes[510], static_cast<std::uint8_t>(0x55));
        CHECK_EQ(bytes[511], static_cast<std::uint8_t>(0xAA));

        const std::uint64_t partition_offset =
            result.layout.partitions[0].first_lba * 512;
        CHECK_EQ(bytes[partition_offset], static_cast<std::uint8_t>(0xEB));
        CHECK_EQ(bytes[partition_offset + 1], static_cast<std::uint8_t>(0x58));
        CHECK_EQ(bytes[partition_offset + 2], static_cast<std::uint8_t>(0x90));
        CHECK(std::equal(bytes.begin() + static_cast<std::ptrdiff_t>(
                                            partition_offset + 3),
                         bytes.begin() + static_cast<std::ptrdiff_t>(
                                            partition_offset + 11),
                         reinterpret_cast<const std::uint8_t*>("SYSLINUX")));
        CHECK_EQ(bytes[partition_offset + 510], static_cast<std::uint8_t>(0x55));
        CHECK_EQ(bytes[partition_offset + 511], static_cast<std::uint8_t>(0xAA));

        // El boot sector apunta al primer sector real de ldlinux.sys.
        const booteable::FileTreeNode* node =
            booteable::find_file_node(result.fat.tree, "ldlinux.sys");
        CHECK(node != nullptr);
        std::uint64_t first_sector = 0;
        if (node != nullptr) {
            CHECK(node->first_cluster != 0);
            first_sector =
                result.fat.info.first_data_sector +
                (static_cast<std::uint64_t>(node->first_cluster) - 2) *
                    result.fat.info.cluster_sectors;
        }

        std::string error;
        CHECK(booteable::verify_syslinux_install(
            media.output, result.layout.partitions[0].first_lba,
            plan.patch.mbr_code, plan.patch.vbr_code,
            plan.patch.ldlinux_template, first_sector, error));
        CHECK(error.empty());

        MediaVerifier verifier;
        booteable::ImageManifest manifest;
        CHECK(verifier.verify(media.output, result.files, "BOOTEABLE",
                              manifest, error));
        std::filesystem::remove(media.output);
    }

    // --- Combinaciones rechazadas ----------------------------------------
    {
        BootRequest request;
        request.config =
            make_config(PartitionScheme::Gpt, FirmwareTarget::Bios,
                        FileSystemKind::Fat32);
        request.available = {
            BootInput{"isolinux/isolinux.cfg", cfg_path, 0, 0},
        };
        const BootPlan plan = booteable::plan_boot(request);
        CHECK(!plan.ok);
        CHECK(!plan.error.empty());
    }
    {
        BootRequest request;
        request.config =
            make_config(PartitionScheme::Mbr, FirmwareTarget::Bios,
                        FileSystemKind::Fat16);
        request.available = {};
        const BootPlan plan = booteable::plan_boot(request);
        CHECK(!plan.ok);
        CHECK(!plan.error.empty());
    }
    {
        BootRequest request;
        request.config = make_config(PartitionScheme::Mbr,
                                     FirmwareTarget::Hybrid,
                                     FileSystemKind::Fat32);
        const BootPlan plan = booteable::plan_boot(request);
        CHECK(!plan.ok);
        CHECK(!plan.error.empty());
    }

    // --- El parcheo de ldlinux.sys deja el mapa y el checksum coherentes --
    {
        const std::vector<std::uint8_t> template_bytes(
            booteable::kSyslinuxLdlinux,
            booteable::kSyslinuxLdlinux + booteable::kSyslinuxLdlinuxSize);
        std::vector<std::uint8_t> patched;
        std::string error;
        CHECK(booteable::patch_syslinux_ldlinux(template_bytes, 34, patched,
                                                error));
        CHECK(patched.size() == booteable::kSyslinuxLdlinuxSize);
        const std::uint32_t offset = magic_in(patched);
        CHECK(offset != 0xFFFFFFFFu);
        if (offset != 0xFFFFFFFFu) {
            CHECK_EQ(booteable::read_le16(patched.data() + offset + 8),
                     std::uint16_t{115});
            CHECK_EQ(booteable::read_le16(patched.data() + offset + 10),
                     std::uint16_t{2});
            CHECK_EQ(booteable::read_le32(patched.data() + offset + 12),
                     std::uint32_t{14720});
            const std::uint16_t epa =
                booteable::read_le16(patched.data() + offset + 22);
            const std::size_t area = epa;
            const std::uint16_t secptr =
                booteable::read_le16(patched.data() + area + 10);
            CHECK_EQ(booteable::read_le64(patched.data() + secptr),
                     std::uint64_t{35});
            CHECK_EQ(booteable::read_le16(patched.data() + secptr + 8),
                     std::uint16_t{114});
            std::uint32_t sum = 0;
            const std::uint32_t dwords =
                booteable::read_le32(patched.data() + offset + 12);
            for (std::uint32_t index = 0; index < dwords; ++index) {
                sum += booteable::read_le32(
                    patched.data() + static_cast<std::size_t>(index) * 4);
            }
            CHECK_EQ(sum, std::uint32_t{0x3EB202FEu});
        }
    }

    std::filesystem::remove(efi_path);
    std::filesystem::remove(grub_path);
    std::filesystem::remove(doc_path);
    std::filesystem::remove(fake_efi);
    std::filesystem::remove(cfg_path);
    std::filesystem::remove(module_path);
}
