#include "image/MediaImageBuilder.hpp"
#include "image/MediaVerifier.hpp"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "TestHarness.hpp"
#include "domain/Types.hpp"
#include "partition/PartitionLayout.hpp"

namespace {

using booteable::FileSystemKind;
using booteable::FirmwareTarget;
using booteable::ImageManifest;
using booteable::MediaBuildRequest;
using booteable::MediaBuildResult;
using booteable::MediaConfig;
using booteable::MediaFile;
using booteable::MediaSourceFile;
using booteable::MediaVerifier;
using booteable::PartitionScheme;

std::filesystem::path work_dir() {
    const std::filesystem::path dir =
        std::filesystem::temp_directory_path() / "booteable-wp11-tests";
    std::filesystem::create_directories(dir);
    return dir;
}

std::filesystem::path unique_path(const std::string& name) {
    static int counter = 0;
    ++counter;
    return work_dir() /
           (std::to_string(counter) + "-" + name);
}

std::vector<std::uint8_t> make_pattern(std::size_t size,
                                       std::uint8_t seed) {
    std::vector<std::uint8_t> data(size, 0);
    for (std::size_t index = 0; index < size; ++index) {
        data[index] = static_cast<std::uint8_t>(seed + index * 7u);
    }
    return data;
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

MediaConfig make_config(PartitionScheme scheme, FirmwareTarget target,
                        FileSystemKind fs, std::uint64_t mib,
                        std::uint32_t sector = 512) {
    MediaConfig config;
    config.device.size_bytes = mib * booteable::kMib;
    config.device.logical_sector = sector;
    config.scheme = scheme;
    config.target = target;
    config.fs = fs;
    config.format.volume_label = "BOOTEABLE";
    config.mode = booteable::PrepMode::Builtin;
    return config;
}

MediaBuildResult build(MediaConfig config,
                       const std::filesystem::path& output,
                       std::vector<MediaSourceFile> files) {
    MediaBuildRequest request;
    request.output = output;
    request.config = config;
    request.files = std::move(files);
    return booteable::build_media_image(request);
}

std::uint8_t read_byte(const std::vector<std::uint8_t>& data,
                       std::size_t offset) {
    return offset < data.size() ? data[offset] : 0;
}

void expect_verify_fails(const std::filesystem::path& path,
                         const std::vector<MediaFile>& files) {
    MediaVerifier verifier;
    ImageManifest manifest;
    std::string error;
    CHECK(!verifier.verify(path, files, "BOOTEABLE", manifest, error));
    CHECK(!error.empty());
}

void corrupt_and_check(const std::vector<std::uint8_t>& good,
                       const std::filesystem::path& path,
                       const std::vector<MediaFile>& files,
                       std::size_t offset) {
    std::vector<std::uint8_t> damaged = good;
    damaged[offset] = static_cast<std::uint8_t>(damaged[offset] ^ 0x5A);
    write_file(path, damaged);
    expect_verify_fails(path, files);
}

} // namespace

void run_media_builder_tests() {
    const std::filesystem::path efi_source = unique_path("BOOTX64.EFI");
    const std::filesystem::path text_source = unique_path("guia.txt");
    const std::vector<std::uint8_t> efi_bytes = make_pattern(4096, 0x31);
    const std::vector<std::uint8_t> text_bytes = make_pattern(1536, 0x90);
    write_file(efi_source, efi_bytes);
    write_file(text_source, text_bytes);

    const std::vector<MediaSourceFile> sources = {
        MediaSourceFile{"EFI/BOOT/BOOTX64.EFI", efi_source, 0,
                        efi_bytes.size(), {}},
        MediaSourceFile{"docs/Guia de uso.txt", text_source, 0,
                        text_bytes.size(), {}},
    };

    // Un archivo de tamaño cero es válido y debe copiarse vacío; no debe
    // interpretarse como "leer desde el offset hasta el final".
    {
        const std::filesystem::path image = unique_path("empty-file.img");
        const std::vector<MediaSourceFile> with_empty = {
            MediaSourceFile{"EFI/BOOT/BOOTX64.EFI", efi_source, 0,
                            efi_bytes.size(), {}},
            MediaSourceFile{"docs/vacio.txt", text_source, 0, 0, {}},
        };
        const MediaBuildResult result = build(
            make_config(PartitionScheme::Gpt, FirmwareTarget::Uefi,
                        FileSystemKind::Fat32, 64),
            image, with_empty);
        CHECK(result.ok);
        CHECK_EQ(result.files.size(), std::size_t{2});
        bool found = false;
        for (const MediaFile& file : result.files) {
            if (file.path == "docs/vacio.txt") {
                found = true;
                CHECK_EQ(file.size_bytes, std::uint64_t{0});
            }
        }
        CHECK(found);
        MediaVerifier verifier;
        ImageManifest manifest;
        std::string error;
        CHECK(verifier.verify(image, result.files, "BOOTEABLE", manifest,
                              error));
    }

    // Debian/Ubuntu traen EFI/BOOT y EFI/boot; en FAT son el mismo directorio
    // y el manifiesto debe usar la ruta canónica que quedó escrita.
    {
        const std::filesystem::path extra_source = unique_path("grubx64.efi");
        const std::vector<std::uint8_t> extra_bytes = make_pattern(777, 0x42);
        write_file(extra_source, extra_bytes);
        const std::vector<MediaSourceFile> mixed = {
            MediaSourceFile{"EFI/BOOT/BOOTX64.EFI", efi_source, 0,
                            efi_bytes.size(), {}},
            MediaSourceFile{"EFI/boot/grubx64.efi", extra_source, 0,
                            extra_bytes.size(), {}},
        };
        const std::filesystem::path image = unique_path("case-merge.img");
        const MediaBuildResult result = build(
            make_config(PartitionScheme::Gpt, FirmwareTarget::Uefi,
                        FileSystemKind::Fat32, 64),
            image, mixed);
        CHECK(result.ok);
        CHECK_EQ(result.files.size(), std::size_t{2});
        bool merged = false;
        for (const MediaFile& file : result.files) {
            if (file.path == "EFI/BOOT/grubx64.efi") {
                merged = true;
            }
        }
        CHECK(merged);
        MediaVerifier verifier;
        ImageManifest manifest;
        std::string error;
        CHECK(verifier.verify(image, result.files, "BOOTEABLE", manifest,
                              error));
    }

    // --- GPT + UEFI + FAT32 ------------------------------------------------
    {
        const std::filesystem::path image = unique_path("gpt-uefi.img");
        const MediaBuildResult result = build(
            make_config(PartitionScheme::Gpt, FirmwareTarget::Uefi,
                        FileSystemKind::Fat32, 64),
            image, sources);
        CHECK(result.ok);
        CHECK(result.error.empty());
        CHECK_EQ(result.layout.partitions.size(), std::size_t{1});
        CHECK_EQ(result.layout.partitions[0].first_lba, 2048ull);
        CHECK_EQ(result.layout.partitions[0].first_lba %
                     (booteable::kMediaAlignmentBytes / 512),
                 std::uint64_t{0});
        CHECK_EQ(result.layout.backup_header_lba,
                 result.layout.total_sectors - 1);
        CHECK(result.fat.info.used_clusters > 0);
        CHECK_EQ(static_cast<int>(result.fat.info.fs),
                 static_cast<int>(FileSystemKind::Fat32));
        CHECK_EQ(result.files.size(), std::size_t{2});
        // El manifiesto cubre metadatos, FAT y datos usados, no los 64 MiB
        // completos: así una USB grande no se llena de ceros.
        CHECK(result.manifest.regions.size() >= std::size_t{3});
        std::uint64_t region_bytes = 0;
        for (const booteable::ImageRegion& region : result.manifest.regions) {
            region_bytes += region.length;
        }
        CHECK(region_bytes < 32ull * booteable::kMib);
        CHECK(!result.manifest.manifest_sha256.empty());

        const std::vector<std::uint8_t> good = read_file(image);
        CHECK_EQ(good.size(),
                 static_cast<std::size_t>(booteable::kMib * 64));
        CHECK(std::equal(good.begin() + 512, good.begin() + 520,
                         reinterpret_cast<const std::uint8_t*>("EFI PART")));
        const std::size_t last = good.size() - 512;
        CHECK(std::equal(good.begin() + static_cast<std::ptrdiff_t>(last),
                         good.begin() +
                             static_cast<std::ptrdiff_t>(last + 8),
                         reinterpret_cast<const std::uint8_t*>("EFI PART")));

        MediaVerifier verifier;
        ImageManifest manifest;
        std::string error;
        CHECK(verifier.verify(image, result.files, "BOOTEABLE", manifest,
                              error));
        CHECK(error.empty());
        CHECK_EQ(manifest.manifest_sha256, result.manifest.manifest_sha256);

        ImageManifest against;
        CHECK(verifier.verify_against(image, result.files, "BOOTEABLE",
                                      result.manifest, against, error));

        // Cualquier byte corrupto en MBR, GPT primaria, GPT de respaldo, FAT
        // o contenido de archivo debe romper la verificación.
        corrupt_and_check(good, image, result.files, 510);
        corrupt_and_check(good, image, result.files, 512 + 20);
        corrupt_and_check(good, image, result.files, 1024);
        corrupt_and_check(good, image, result.files, good.size() - 512 + 16);

        const std::size_t partition_offset = 2048ull * 512;
        const std::size_t fat2_byte =
            partition_offset +
            (static_cast<std::size_t>(result.fat.info.reserved_sectors) +
             result.fat.info.fat_sectors) *
                512 +
            32;
        corrupt_and_check(good, image, result.files, fat2_byte);

        const auto needle = std::search(good.begin(), good.end(),
                                        text_bytes.begin(), text_bytes.end());
        CHECK(needle != good.end());
        if (needle != good.end()) {
            const std::size_t file_offset =
                static_cast<std::size_t>(needle - good.begin());
            corrupt_and_check(good, image, result.files, file_offset);
        }

        // Restaurar el medio bueno para las comprobaciones de manifiesto.
        write_file(image, good);
        CHECK(verifier.verify_against(image, result.files, "BOOTEABLE",
                                      result.manifest, against, error));

        std::filesystem::remove(image);
    }

    // --- MBR + BIOS + FAT16 ------------------------------------------------
    {
        const std::filesystem::path image = unique_path("mbr-bios.img");
        const MediaBuildResult result = build(
            make_config(PartitionScheme::Mbr, FirmwareTarget::Bios,
                        FileSystemKind::Fat16, 64),
            image, sources);
        CHECK(result.ok);
        CHECK_EQ(result.layout.partitions.size(), std::size_t{1});
        CHECK_EQ(result.layout.partitions[0].first_lba, 2048ull);
        CHECK_EQ(static_cast<unsigned>(result.layout.partitions[0].mbr_type),
                 0x0Eu);
        CHECK(result.fat.info.used_clusters > 0);
        CHECK_EQ(static_cast<int>(result.fat.info.fs),
                 static_cast<int>(FileSystemKind::Fat16));

        const std::vector<std::uint8_t> good = read_file(image);
        CHECK_EQ(read_byte(good, 446), static_cast<std::uint8_t>(0x80));
        CHECK_EQ(read_byte(good, 450), static_cast<std::uint8_t>(0x0E));
        CHECK_EQ(static_cast<std::uint64_t>(good[454]) |
                     (static_cast<std::uint64_t>(good[455]) << 8) |
                     (static_cast<std::uint64_t>(good[456]) << 16) |
                     (static_cast<std::uint64_t>(good[457]) << 24),
                 std::uint64_t{2048});

        MediaVerifier verifier;
        ImageManifest manifest;
        std::string error;
        CHECK(verifier.verify(image, result.files, "BOOTEABLE", manifest,
                              error));

        // Firma del MBR y bandera de arranque.
        corrupt_and_check(good, image, result.files, 510);
        corrupt_and_check(good, image, result.files, 446);

        std::filesystem::remove(image);
    }

    // --- MBR + UEFI + FAT32 ------------------------------------------------
    {
        const std::filesystem::path image = unique_path("mbr-uefi.img");
        const MediaBuildResult result = build(
            make_config(PartitionScheme::Mbr, FirmwareTarget::Uefi,
                        FileSystemKind::Fat32, 64),
            image, sources);
        CHECK(result.ok);
        CHECK_EQ(static_cast<unsigned>(result.layout.partitions[0].mbr_type),
                 0x0Cu);
        const std::vector<std::uint8_t> good = read_file(image);
        CHECK_EQ(read_byte(good, 450), static_cast<std::uint8_t>(0x0C));

        MediaVerifier verifier;
        ImageManifest manifest;
        std::string error;
        CHECK(verifier.verify(image, result.files, "BOOTEABLE", manifest,
                              error));

        std::filesystem::remove(image);
    }

    // --- Combinaciones rechazadas -----------------------------------------
    {
        const std::filesystem::path image = unique_path("rejected.img");
        const MediaBuildResult bios_gpt = build(
            make_config(PartitionScheme::Gpt, FirmwareTarget::Bios,
                        FileSystemKind::Fat32, 64),
            image, sources);
        CHECK(!bios_gpt.ok);
        CHECK(!bios_gpt.error.empty());

        const MediaBuildResult gpt_fat16 = build(
            make_config(PartitionScheme::Gpt, FirmwareTarget::Uefi,
                        FileSystemKind::Fat16, 64),
            image, sources);
        CHECK(!gpt_fat16.ok);
        CHECK(!gpt_fat16.error.empty());

        const MediaBuildResult hybrid = build(
            make_config(PartitionScheme::Mbr, FirmwareTarget::Hybrid,
                        FileSystemKind::Fat32, 64),
            image, sources);
        CHECK(!hybrid.ok);
        CHECK(!hybrid.error.empty());

        CHECK(!std::filesystem::exists(image));
    }

    std::filesystem::remove(efi_source);
    std::filesystem::remove(text_source);
}
