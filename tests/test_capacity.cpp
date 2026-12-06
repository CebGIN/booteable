#include "domain/Validation.hpp"

#include "TestHarness.hpp"

namespace {

using booteable::CapacityEstimate;
using booteable::FileSystemKind;
using booteable::FirmwareTarget;
using booteable::ImageInfo;
using booteable::ImageKind;
using booteable::MediaConfig;
using booteable::MediaFile;
using booteable::PartitionScheme;
using booteable::PrepMode;

constexpr std::uint64_t kMib = 1024ull * 1024ull;

MediaConfig make_media(PrepMode mode, FileSystemKind fs = FileSystemKind::Fat32,
                       std::uint64_t size_bytes = 16ull * 1024ull * 1024ull *
                                                  1024ull) {
    MediaConfig config;
    config.device.path = "/dev/sdb";
    config.device.by_id = "/dev/disk/by-id/usb-Test_0001";
    config.device.size_bytes = size_bytes;
    config.device.logical_sector = 512;
    config.device.removable = true;
    config.device.transport = booteable::DeviceTransport::Usb;
    config.image_path = "build/test.iso";
    config.mode = mode;
    config.scheme = PartitionScheme::Gpt;
    config.target = FirmwareTarget::Uefi;
    config.fs = fs;
    config.format.volume_label = "BOOTEABLE";
    config.overwrite_confirmed = true;
    return config;
}

ImageInfo make_image(std::uint64_t size_bytes,
                     ImageKind kind = ImageKind::Iso9660) {
    ImageInfo image;
    image.path = "build/test.iso";
    image.size_bytes = size_bytes;
    image.kind = kind;
    image.has_iso9660 = kind == ImageKind::Iso9660 ||
                        kind == ImageKind::IsoHybrid;
    image.boot = booteable::BootSupport::Uefi;
    return image;
}

bool contains(const std::string& text, const std::string& needle) {
    return text.find(needle) != std::string::npos;
}

} // namespace

void run_capacity_tests() {
    {
        // Raw requiere exactamente el tamaño de la imagen.
        const MediaConfig config = make_media(
            PrepMode::Raw, FileSystemKind::Fat32, 128ull * kMib);
        const CapacityEstimate estimate = booteable::estimate(
            config, make_image(100ull * kMib, ImageKind::RawMbr));
        CHECK(estimate.ok);
        CHECK_EQ(estimate.payload_bytes, 100ull * kMib);
        CHECK_EQ(estimate.overhead_bytes, 0ull);
        CHECK_EQ(estimate.required_bytes, 100ull * kMib);
        CHECK_EQ(estimate.free_after_bytes, 28ull * kMib);
        CHECK_EQ(estimate.max_file_bytes, 0ull);
    }

    {
        const MediaConfig config = make_media(
            PrepMode::Raw, FileSystemKind::Fat32, 128ull * kMib);
        const CapacityEstimate estimate = booteable::estimate(
            config, make_image(200ull * kMib, ImageKind::RawMbr));
        CHECK(!estimate.ok);
        CHECK(contains(estimate.error, "Se necesitan"));
        CHECK(contains(estimate.error, "128 MiB"));
    }

    {
        // Extracción: el requerido incluye partición, FAT y respaldo GPT.
        const MediaConfig config = make_media(
            PrepMode::IsoExtract, FileSystemKind::Fat32, 512ull * kMib);
        const CapacityEstimate estimate =
            booteable::estimate(config, make_image(100ull * kMib));
        CHECK(estimate.ok);
        CHECK_EQ(estimate.payload_bytes, 100ull * kMib);
        CHECK(estimate.required_bytes > estimate.payload_bytes);
        CHECK_EQ(estimate.max_file_bytes, booteable::kFatMaxFileBytes);
        CHECK(estimate.free_after_bytes > 0);
    }

    {
        const MediaConfig config = make_media(
            PrepMode::IsoExtract, FileSystemKind::Fat32, 64ull * kMib);
        const CapacityEstimate estimate =
            booteable::estimate(config, make_image(1024ull * kMib));
        CHECK(!estimate.ok);
        CHECK(contains(estimate.error, "Se necesitan"));
        CHECK(contains(estimate.error, "64 MiB"));
    }

    {
        // Un archivo mayor a 4 GiB − 1 se rechaza aunque el destino sobre.
        const MediaConfig config = make_media(PrepMode::IsoExtract);
        std::vector<MediaFile> files;
        files.push_back(MediaFile{"big.bin", booteable::kFatMaxFileBytes + 1, 0,
                                  {}});
        const CapacityEstimate estimate =
            booteable::estimate(config, make_image(0), files);
        CHECK(!estimate.ok);
        CHECK(contains(estimate.error, "big.bin"));
        CHECK(contains(estimate.error, "4 GiB − 1"));
    }

    {
        // Exactamente 4 GiB − 1 entra si el destino tiene espacio.
        const MediaConfig config = make_media(
            PrepMode::IsoExtract, FileSystemKind::Fat32,
            8ull * 1024ull * 1024ull * 1024ull);
        std::vector<MediaFile> files;
        files.push_back(MediaFile{"max.bin", booteable::kFatMaxFileBytes, 0,
                                  {}});
        const CapacityEstimate estimate =
            booteable::estimate(config, make_image(0), files);
        CHECK(estimate.ok);
        CHECK_EQ(estimate.payload_bytes, booteable::kFatMaxFileBytes);
    }

    {
        // FAT16 no admite un volumen de 5 GiB aunque el destino sea grande.
        const MediaConfig config =
            make_media(PrepMode::IsoExtract, FileSystemKind::Fat16);
        const CapacityEstimate estimate =
            booteable::estimate(config, make_image(5ull * 1024ull * kMib));
        CHECK(!estimate.ok);
        CHECK(contains(estimate.error, "FAT16"));
    }

    {
        const MediaConfig config =
            make_media(PrepMode::IsoExtract, FileSystemKind::Fat16);
        const CapacityEstimate estimate =
            booteable::estimate(config, make_image(100ull * kMib));
        CHECK(estimate.ok);
    }

    {
        // FAT32 exige un volumen mínimo: 16 MiB no alcanzan.
        const MediaConfig config = make_media(
            PrepMode::IsoExtract, FileSystemKind::Fat32, 16ull * kMib);
        const CapacityEstimate estimate =
            booteable::estimate(config, make_image(1ull * kMib));
        CHECK(!estimate.ok);
        CHECK(contains(estimate.error, "Se necesitan"));
    }

    {
        const MediaConfig config = make_media(PrepMode::IsoExtract);
        const CapacityEstimate estimate =
            booteable::estimate(config, make_image(100ull * kMib), {});
        CHECK(estimate.ok);
    }

    {
        // Con lista de archivos, el payload es la suma y no el tamaño ISO.
        const MediaConfig config = make_media(
            PrepMode::IsoExtract, FileSystemKind::Fat32, 512ull * kMib);
        std::vector<MediaFile> files;
        files.push_back(MediaFile{"a.bin", 10ull * kMib, 0, {}});
        files.push_back(MediaFile{"b.bin", 20ull * kMib, 0, {}});
        const CapacityEstimate estimate = booteable::estimate(
            config, make_image(1024ull * kMib), files);
        CHECK(estimate.ok);
        CHECK_EQ(estimate.payload_bytes, 30ull * kMib);
    }

    {
        // El modo integrado usa la geometría P1 como referencia.
        const MediaConfig config =
            make_media(PrepMode::Builtin, FileSystemKind::Fat32);
        const CapacityEstimate estimate =
            booteable::estimate(config, ImageInfo{});
        CHECK(estimate.ok);
        CHECK_EQ(estimate.required_bytes,
                 booteable::default_esp_bytes(config.device.logical_sector));
    }

    {
        MediaConfig config = make_media(PrepMode::IsoExtract);
        config.format.cluster_bytes = 1000;
        const CapacityEstimate estimate =
            booteable::estimate(config, make_image(100ull * kMib));
        CHECK(!estimate.ok);
        CHECK_EQ(estimate.error,
                 std::string("El clúster debe ser una potencia de dos entre "
                             "512 B y 64 KiB."));
    }

    {
        CHECK(booteable::is_supported_cluster_size(512));
        CHECK(booteable::is_supported_cluster_size(4096));
        CHECK(booteable::is_supported_cluster_size(65536));
        CHECK(!booteable::is_supported_cluster_size(0));
        CHECK(!booteable::is_supported_cluster_size(1000));
        CHECK(!booteable::is_supported_cluster_size(131072));
    }
}
