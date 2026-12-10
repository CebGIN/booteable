#include "image/ImageProbe.hpp"

#include <cstring>
#include <string>
#include <vector>

#include "core/Bytes.hpp"
#include "domain/Validation.hpp"
#include "IsoFixture.hpp"
#include "TestHarness.hpp"

namespace {

using booteable::BootSupport;
using booteable::has_boot;
using booteable::ImageInfo;
using booteable::ImageKind;
using booteable::ImageProbe;
using booteable::MediaFile;
using booteable::PartitionScheme;
using booteable::test::build_iso;
using booteable::test::IsoFixtureOptions;
using booteable::test::MemoryImage;

constexpr std::size_t kSector = 2048;

bool contains(const std::string& text, const std::string& needle) {
    return text.find(needle) != std::string::npos;
}

void put_mbr(MemoryImage& image, std::uint8_t type) {
    std::vector<std::uint8_t> sector(512, 0);
    sector[510] = 0x55;
    sector[511] = 0xAA;
    sector[450] = type;
    booteable::put_le32(sector.data() + 454, 1);
    booteable::put_le32(sector.data() + 458, 64);
    image.write_at(0, sector.data(), sector.size());
}

void put_gpt(MemoryImage& image, std::uint64_t offset) {
    const char signature[] = "EFI PART";
    image.write_at(offset, signature, sizeof(signature) - 1);
}

ImageInfo probe(const MemoryImage& image, std::vector<MediaFile>& files,
                std::string& error) {
    ImageProbe probe;
    ImageInfo info;
    CHECK(probe.probe(image, info, files, error));
    return info;
}

MemoryImage make_iso(const IsoFixtureOptions& options, std::string& error) {
    MemoryImage image;
    CHECK(build_iso(image, options, error));
    return image;
}

} // namespace

void run_image_probe_tests() {
    {
        IsoFixtureOptions options;
        std::string error;
        const MemoryImage image = make_iso(options, error);
        std::vector<MediaFile> files;
        const ImageInfo info = probe(image, files, error);
        CHECK(error.empty());
        CHECK(info.kind == ImageKind::Iso9660);
        CHECK(info.has_iso9660);
        CHECK(info.has_joliet);
        CHECK(!info.hybrid);
        CHECK(!info.requires_exact_size);
        CHECK(info.detected_scheme == PartitionScheme::Mbr);
        CHECK(has_boot(info.boot, BootSupport::Bios));
        CHECK(has_boot(info.boot, BootSupport::Uefi));
        CHECK_EQ(info.bios_loader_path, std::string("isolinux/isolinux.bin"));
        CHECK_EQ(info.efi_loader_path, std::string("efi/boot/bootx64.efi"));
        CHECK(files.size() >= 6);
        CHECK(info.warnings.empty());
    }

    {
        IsoFixtureOptions options;
        std::string error;
        MemoryImage image = make_iso(options, error);
        put_mbr(image, 0x0C);
        std::vector<MediaFile> files;
        const ImageInfo info = probe(image, files, error);
        CHECK(info.kind == ImageKind::IsoHybrid);
        CHECK(info.hybrid);
        CHECK(info.detected_scheme == PartitionScheme::Mbr);
    }

    {
        MemoryImage image(1024 * kSector);
        put_mbr(image, 0xEE);
        put_gpt(image, 512);
        std::vector<MediaFile> files;
        std::string error;
        const ImageInfo info = probe(image, files, error);
        CHECK(info.kind == ImageKind::RawGpt);
        CHECK(info.detected_scheme == PartitionScheme::Gpt);
        CHECK_EQ(info.sector_size, 512u);
        CHECK(info.requires_exact_size);
        CHECK(files.empty());
    }

    {
        MemoryImage image(1024 * 4096ull);
        put_mbr(image, 0xEE);
        put_gpt(image, 4096);
        std::vector<MediaFile> files;
        std::string error;
        const ImageInfo info = probe(image, files, error);
        CHECK(info.kind == ImageKind::RawGpt);
        CHECK_EQ(info.sector_size, 4096u);
    }

    {
        MemoryImage image(1024 * kSector);
        put_mbr(image, 0x0C);
        std::vector<MediaFile> files;
        std::string error;
        const ImageInfo info = probe(image, files, error);
        CHECK(info.kind == ImageKind::RawMbr);
        CHECK(info.detected_scheme == PartitionScheme::Mbr);
        CHECK(!info.requires_exact_size);
    }

    {
        MemoryImage image(64 * kSector);
        const char udf[] = "BEA01";
        image.write_at(16 * kSector + 8, udf, sizeof(udf) - 1);
        std::vector<MediaFile> files;
        std::string error;
        const ImageInfo info = probe(image, files, error);
        CHECK(info.kind == ImageKind::Udf);
        CHECK(info.has_udf);
        CHECK(!contains(error, "No se pudo"));
        bool warned = false;
        for (const std::string& warning : info.warnings) {
            if (contains(warning, "UDF")) {
                warned = true;
            }
        }
        CHECK(warned);
    }

    {
        MemoryImage image(64 * kSector);
        std::vector<MediaFile> files;
        std::string error;
        const ImageInfo info = probe(image, files, error);
        CHECK(info.kind == ImageKind::Unknown);
        CHECK(info.boot == BootSupport::None);
        CHECK(files.empty());
        bool warned = false;
        for (const std::string& warning : info.warnings) {
            if (contains(warning, "No se reconoce")) {
                warned = true;
            }
        }
        CHECK(warned);
    }

    {
        IsoFixtureOptions options;
        options.visible_efi = false;
        std::string error;
        const MemoryImage image = make_iso(options, error);
        std::vector<MediaFile> files;
        const ImageInfo info = probe(image, files, error);
        CHECK(has_boot(info.boot, BootSupport::Uefi));
        CHECK(info.efi_loader_path.empty());
        bool warned = false;
        for (const std::string& warning : info.warnings) {
            if (contains(warning, "El Torito")) {
                warned = true;
            }
        }
        CHECK(warned);
    }

    {
        // SYSLINUX se incrusta en el binario: una ISO sin El Torito BIOS y sin
        // isolinux.bin pero con isolinux.cfg visible sí puede extraerse a BIOS.
        IsoFixtureOptions options;
        options.bios = false;
        options.uefi = true;
        options.visible_bios = false;
        std::string error;
        const MemoryImage image = make_iso(options, error);
        std::vector<MediaFile> files;
        const ImageInfo info = probe(image, files, error);
        CHECK(has_boot(info.boot, BootSupport::Bios));
        CHECK(has_boot(info.boot, BootSupport::Uefi));
        CHECK_EQ(info.bios_loader_path, std::string("isolinux/isolinux.cfg"));
        bool warned = false;
        for (const std::string& warning : info.warnings) {
            if (contains(warning, "no incluye isolinux")) {
                warned = true;
            }
        }
        CHECK(!warned);

        booteable::MediaConfig config;
        config.device.size_bytes = 64ull * 1024ull * 1024ull;
        config.device.logical_sector = 512;
        config.image_path = "build/test-linux.iso";
        config.mode = booteable::PrepMode::IsoExtract;
        config.scheme = booteable::PartitionScheme::Mbr;
        config.target = booteable::FirmwareTarget::Bios;
        config.fs = booteable::FileSystemKind::Fat16;
        config.overwrite_confirmed = true;
        CHECK(booteable::validate_media_config(config, info, files).ok());
    }

    {
        IsoFixtureOptions options;
        std::string error;
        const MemoryImage image = make_iso(options, error);
        const std::vector<std::uint8_t> before = image.bytes();
        std::vector<MediaFile> files;
        probe(image, files, error);
        CHECK(before == image.bytes());
    }

    {
        IsoFixtureOptions options;
        std::string error;
        const MemoryImage image = make_iso(options, error);
        std::vector<MediaFile> files;
        const ImageInfo info = probe(image, files, error);

        booteable::MediaConfig config;
        config.device.path = "/dev/sdb";
        config.device.size_bytes = 64ull * 1024ull * 1024ull;
        config.device.logical_sector = 512;
        config.image_path = "build/test-linux.iso";
        config.mode = booteable::PrepMode::IsoExtract;
        config.scheme = PartitionScheme::Gpt;
        config.target = booteable::FirmwareTarget::Uefi;
        config.fs = booteable::FileSystemKind::Fat32;
        config.overwrite_confirmed = true;

        const booteable::ValidationReport report =
            booteable::validate_media_config(config, info, files);
        CHECK(report.ok());
        const booteable::CapabilityReport capabilities =
            booteable::capabilities(info, config);
        CHECK(capabilities.raw);
        CHECK(capabilities.iso_extract);
        CHECK(!capabilities.targets.empty());
        CHECK(!capabilities.schemes.empty());
    }

    {
        MemoryImage image(256);
        std::vector<MediaFile> files;
        std::string error;
        ImageProbe inspector;
        ImageInfo info;
        CHECK(!inspector.probe(image, info, files, error));
        CHECK(contains(error, "pequeña"));
    }
}
