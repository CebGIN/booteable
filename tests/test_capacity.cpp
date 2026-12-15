#include "domain/Validation.hpp"

#include <cstdint>
#include <limits>
#include <string>
#include <vector>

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
constexpr std::uint64_t kGib = 1024ull * kMib;

MediaConfig make_media(PrepMode mode, FileSystemKind fs = FileSystemKind::Fat32,
                       std::uint64_t size_bytes = 16ull * 1024ull * kMib) {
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
        CHECK(contains(estimate.error, booteable::bytes_text(128ull * kMib)));
    }

    {
        // Extracción: el requerido incluye partición, FAT, cargador,
        // configuración, margen de seguridad y respaldo GPT.
        const MediaConfig config = make_media(
            PrepMode::IsoExtract, FileSystemKind::Fat32, 512ull * kMib);
        const CapacityEstimate estimate =
            booteable::estimate(config, make_image(100ull * kMib));
        CHECK(estimate.ok);
        CHECK_EQ(estimate.payload_bytes, 100ull * kMib);
        CHECK(estimate.required_bytes > estimate.payload_bytes);
        CHECK(estimate.overhead_bytes > booteable::kMediaAlignmentBytes);
        CHECK(estimate.required_bytes >=
              booteable::kMediaAlignmentBytes +
                  booteable::kFat32MinClusters * 512ull +
                  booteable::kMediaAlignmentBytes);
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
        CHECK(contains(estimate.error, booteable::bytes_text(64ull * kMib)));
    }

    {
        // FAT16 no entra aunque el destino sobre: el motivo debe ser el FS,
        // no la capacidad del dispositivo.
        const MediaConfig config =
            make_media(PrepMode::IsoExtract, FileSystemKind::Fat16);
        const CapacityEstimate estimate =
            booteable::estimate(config, make_image(5ull * kGib));
        CHECK(!estimate.ok);
        CHECK(contains(estimate.error, "FAT16"));
        CHECK(!contains(estimate.error, "Se necesitan"));
    }

    {
        // FAT32 también tiene un tamaño máximo propio, independiente del
        // destino. Se distingue de "capacidad insuficiente".
        const std::uint64_t maximum_volume =
            booteable::kFat32MaxClusters * 65536ull;
        const MediaConfig config = make_media(
            PrepMode::IsoExtract, FileSystemKind::Fat32, maximum_volume);
        const CapacityEstimate estimate =
            booteable::estimate(config, make_image(maximum_volume));
        CHECK(!estimate.ok);
        CHECK(contains(estimate.error, "FAT32"));
        CHECK(!contains(estimate.error, "Se necesitan"));
    }

    {
        // FAT32 exige al menos 65 525 clústeres. Con 40 MiB el volumen mínimo
        // entra; con 32 MiB el plan es válido pero no cabe en el destino.
        const MediaConfig large = make_media(
            PrepMode::IsoExtract, FileSystemKind::Fat32, 40ull * kMib);
        const CapacityEstimate fits =
            booteable::estimate(large, make_image(1ull * kMib));
        CHECK(fits.ok);
        CHECK(fits.required_bytes >=
              booteable::kFat32MinClusters * 512ull);

        const MediaConfig small = make_media(
            PrepMode::IsoExtract, FileSystemKind::Fat32, 32ull * kMib);
        const CapacityEstimate no_space =
            booteable::estimate(small, make_image(1ull * kMib));
        CHECK(!no_space.ok);
        CHECK(contains(no_space.error, "Se necesitan"));
        CHECK(!contains(no_space.error, "no entra en FAT32"));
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
            PrepMode::IsoExtract, FileSystemKind::Fat32, 8ull * kGib);
        std::vector<MediaFile> files;
        files.push_back(MediaFile{"max.bin", booteable::kFatMaxFileBytes, 0,
                                  {}});
        const CapacityEstimate estimate =
            booteable::estimate(config, make_image(0), files);
        CHECK(estimate.ok);
        CHECK_EQ(estimate.payload_bytes, booteable::kFatMaxFileBytes);
    }

    {
        const MediaConfig config =
            make_media(PrepMode::IsoExtract, FileSystemKind::Fat16);
        const CapacityEstimate estimate =
            booteable::estimate(config, make_image(100ull * kMib));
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
        // La imagen integrada siempre está disponible y sus opciones son fijas.
        const MediaConfig config = make_media(PrepMode::Builtin);
        const booteable::CapabilityReport caps =
            booteable::capabilities(ImageInfo{}, config);
        CHECK(caps.builtin);
        CHECK_EQ(caps.schemes.size(), std::size_t{1});
        CHECK(caps.schemes.front() == PartitionScheme::Gpt);
        CHECK_EQ(caps.targets.size(), std::size_t{1});
        CHECK(caps.targets.front() == FirmwareTarget::Uefi);
        CHECK_EQ(caps.filesystems.size(), std::size_t{1});
        CHECK(caps.filesystems.front() == FileSystemKind::Fat32);
        CHECK(caps.reasons.empty());
    }

    {
        // El builtin ignora la ISO elegida: ni la agranda ni la achica.
        const MediaConfig config = make_media(
            PrepMode::Builtin, FileSystemKind::Fat32, 128ull * kMib);
        const CapacityEstimate estimate = booteable::estimate(
            config, make_image(5ull * kGib));
        CHECK(estimate.ok);
        CHECK_EQ(estimate.required_bytes,
                 booteable::default_esp_bytes(config.device.logical_sector));
    }

    {
        // Una imagen pequeña no puede hacer pasar un destino que no entra en
        // la geometría P1.
        const MediaConfig config = make_media(
            PrepMode::Builtin, FileSystemKind::Fat32, 1ull * kMib);
        const CapacityEstimate estimate = booteable::estimate(
            config, make_image(1ull * kMib));
        CHECK(!estimate.ok);
        CHECK(contains(estimate.error, booteable::bytes_text(64ull * kMib)));
    }

    {
        // FAT32 con sector de 512 B no puede superar los 32 bits de
        // BPB_TotSec32, aunque la cantidad de clústeres permita más.
        const MediaConfig config = make_media(
            PrepMode::IsoExtract, FileSystemKind::Fat32, 8192ull * kGib);
        const CapacityEstimate estimate = booteable::estimate(
            config, make_image(4096ull * kGib));
        CHECK(!estimate.ok);
        CHECK(contains(estimate.error, "FAT32"));
        CHECK(!contains(estimate.error, "Se necesitan"));
    }

    {
        // Con sector de 4096 B el mismo volumen de 4 TiB sí entra en FAT32.
        MediaConfig config = make_media(
            PrepMode::IsoExtract, FileSystemKind::Fat32, 8192ull * kGib);
        config.device.logical_sector = 4096;
        const CapacityEstimate estimate = booteable::estimate(
            config, make_image(4096ull * kGib));
        CHECK(estimate.ok);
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
        // Un clúster explícito válido por potencia de dos pero demasiado grande
        // para el volumen no debe fingir que entra en FAT32.
        MediaConfig config = make_media(
            PrepMode::IsoExtract, FileSystemKind::Fat32, 16ull * kGib);
        config.format.cluster_bytes = 4096;
        const CapacityEstimate estimate =
            booteable::estimate(config, make_image(100ull * kMib));
        CHECK(!estimate.ok);
        CHECK(contains(estimate.error, "clúster elegido"));
        CHECK(contains(estimate.error, "FAT32"));
    }

    {
        // La aritmética de capacidad no se desborda con UINT64_MAX.
        const std::uint64_t maximum =
            std::numeric_limits<std::uint64_t>::max();
        const MediaConfig config =
            make_media(PrepMode::IsoExtract, FileSystemKind::Fat32, maximum);
        const CapacityEstimate estimate =
            booteable::estimate(config, make_image(maximum));
        CHECK(!estimate.ok);
        CHECK(!estimate.error.empty());
        CHECK_EQ(estimate.required_bytes, 0ull);
    }

    {
        const std::uint64_t maximum =
            std::numeric_limits<std::uint64_t>::max();
        std::uint64_t out = 1234;
        CHECK(!booteable::checked_add(maximum, 1, out));
        CHECK_EQ(out, 1234ull);
        CHECK(!booteable::checked_add(maximum, 1).has_value());
        const auto add_ok = booteable::checked_add(maximum - 1, 1);
        CHECK(add_ok.has_value());
        CHECK_EQ(add_ok.value_or(0), maximum);

        CHECK(!booteable::checked_mul(maximum, 2, out));
        CHECK_EQ(out, 1234ull);
        CHECK(!booteable::checked_mul(maximum, 2).has_value());
        const auto mul_ok = booteable::checked_mul(maximum, 1);
        CHECK(mul_ok.has_value());
        CHECK_EQ(mul_ok.value_or(0), maximum);

        CHECK(!booteable::checked_round_up(maximum, 4096, out));
        CHECK_EQ(out, 1234ull);
        CHECK(!booteable::checked_round_up(maximum, 4096).has_value());
        const auto round_ok = booteable::checked_round_up(4095, 4096);
        CHECK(round_ok.has_value());
        CHECK_EQ(round_ok.value_or(0), 4096ull);
        const auto round_top = booteable::checked_round_up(maximum - 2, 2);
        CHECK(round_top.has_value());
        CHECK_EQ(round_top.value_or(0), maximum - 1);
        const auto round_zero = booteable::checked_round_up(4096, 0);
        CHECK(round_zero.has_value());
        CHECK_EQ(round_zero.value_or(0), 4096ull);
    }

    {
        CHECK_EQ(booteable::bytes_text(0), std::string("0 B"));
        CHECK_EQ(booteable::bytes_text(512), std::string("512 B"));
        CHECK_EQ(booteable::bytes_text(1024), std::string("1.0 KiB"));
        CHECK_EQ(booteable::bytes_text(1536), std::string("1.5 KiB"));
        CHECK_EQ(booteable::bytes_text(1500), std::string("1.5 KiB"));
        CHECK_EQ(booteable::bytes_text(64ull * kMib),
                 std::string("64.0 MiB"));
        CHECK_EQ(booteable::bytes_text(kGib), std::string("1.0 GiB"));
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
