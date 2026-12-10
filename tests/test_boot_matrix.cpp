#include "domain/Validation.hpp"

#include "TestHarness.hpp"

namespace {

using booteable::BootSupport;
using booteable::FileSystemKind;
using booteable::FirmwareTarget;
using booteable::ImageInfo;
using booteable::ImageKind;
using booteable::MediaConfig;
using booteable::MediaFile;
using booteable::PartitionScheme;
using booteable::PrepMode;
using booteable::ValidationReport;

MediaConfig make_media(PrepMode mode = PrepMode::IsoExtract,
                       PartitionScheme scheme = PartitionScheme::Gpt,
                       FirmwareTarget target = FirmwareTarget::Uefi,
                       FileSystemKind fs = FileSystemKind::Fat32,
                       std::uint64_t size_bytes = 16ull * 1024ull * 1024ull *
                                                  1024ull) {
    MediaConfig config;
    config.device.path = "/dev/sdb";
    config.device.by_id = "/dev/disk/by-id/usb-Test_0001";
    config.device.model = "Test USB";
    config.device.serial = "0001";
    config.device.size_bytes = size_bytes;
    config.device.logical_sector = 512;
    config.device.removable = true;
    config.device.transport = booteable::DeviceTransport::Usb;
    config.image_path = "build/test-linux.iso";
    config.mode = mode;
    config.scheme = scheme;
    config.target = target;
    config.fs = fs;
    config.format.volume_label = "BOOTEABLE";
    config.overwrite_confirmed = true;
    return config;
}

ImageInfo make_iso(BootSupport boot =
                       BootSupport::Bios | BootSupport::Uefi,
                   std::uint64_t size_bytes = 700ull * 1024ull * 1024ull) {
    ImageInfo image;
    image.path = "build/test-linux.iso";
    image.size_bytes = size_bytes;
    image.kind = ImageKind::Iso9660;
    image.has_iso9660 = true;
    image.has_joliet = true;
    image.boot = boot;
    if (booteable::has_boot(boot, BootSupport::Uefi)) {
        image.efi_loader_path = "EFI/BOOT/BOOTX64.EFI";
    }
    if (booteable::has_boot(boot, BootSupport::Bios)) {
        image.bios_loader_path = "isolinux/isolinux.bin";
    }
    return image;
}

bool has_issue(const ValidationReport& report, const char* field) {
    for (const auto& issue : report.issues) {
        if (issue.field == field) {
            return true;
        }
    }
    return false;
}

std::string issue_message(const ValidationReport& report, const char* field) {
    for (const auto& issue : report.issues) {
        if (issue.field == field) {
            return issue.message;
        }
    }
    return {};
}

bool contains(const std::string& text, const std::string& needle) {
    return text.find(needle) != std::string::npos;
}

bool has_scheme(const booteable::CapabilityReport& report,
                PartitionScheme scheme) {
    for (PartitionScheme value : report.schemes) {
        if (value == scheme) {
            return true;
        }
    }
    return false;
}

bool has_target(const booteable::CapabilityReport& report,
                FirmwareTarget target) {
    for (FirmwareTarget value : report.targets) {
        if (value == target) {
            return true;
        }
    }
    return false;
}

bool has_fs(const booteable::CapabilityReport& report, FileSystemKind fs) {
    for (FileSystemKind value : report.filesystems) {
        if (value == fs) {
            return true;
        }
    }
    return false;
}

} // namespace

void run_boot_matrix_tests() {
    {
        // El modo integrado conserva la combinación histórica GPT/UEFI/FAT32.
        const MediaConfig config = make_media(PrepMode::Builtin);
        CHECK(booteable::validate_media_config(config, ImageInfo{}).ok());
    }

    {
        const MediaConfig config = make_media();
        const ImageInfo image = make_iso();
        CHECK(booteable::validate_media_config(config, image).ok());
    }

    {
        const MediaConfig config =
            make_media(PrepMode::IsoExtract, PartitionScheme::Mbr);
        CHECK(booteable::validate_media_config(config, make_iso()).ok());
    }

    {
        const MediaConfig config = make_media(
            PrepMode::IsoExtract, PartitionScheme::Mbr, FirmwareTarget::Bios);
        CHECK(booteable::validate_media_config(config, make_iso()).ok());
    }

    {
        const MediaConfig config = make_media(
            PrepMode::IsoExtract, PartitionScheme::Mbr, FirmwareTarget::Bios,
            FileSystemKind::Fat16);
        CHECK(booteable::validate_media_config(config, make_iso()).ok());
    }

    {
        // BIOS + GPT se rechaza con el mensaje normativo.
        const MediaConfig config = make_media(
            PrepMode::IsoExtract, PartitionScheme::Gpt, FirmwareTarget::Bios);
        const ValidationReport report =
            booteable::validate_media_config(config, make_iso());
        CHECK(!report.ok());
        CHECK(has_issue(report, "scheme"));
        CHECK_EQ(issue_message(report, "scheme"),
                 std::string("BIOS con GPT requiere BIOS Boot Partition y un "
                             "cargador GRUB; elegí MBR."));
    }

    {
        // Una ISO solo UEFI no puede extraerse para BIOS.
        const MediaConfig config = make_media(
            PrepMode::IsoExtract, PartitionScheme::Mbr, FirmwareTarget::Bios);
        const ImageInfo image = make_iso(BootSupport::Uefi);
        const ValidationReport report =
            booteable::validate_media_config(config, image);
        CHECK(!report.ok());
        CHECK(has_issue(report, "target"));
        CHECK(contains(issue_message(report, "target"), "isolinux"));
    }

    {
        // Una ISO solo BIOS no puede extraerse para UEFI.
        const MediaConfig config = make_media();
        const ImageInfo image = make_iso(BootSupport::Bios);
        const ValidationReport report =
            booteable::validate_media_config(config, image);
        CHECK(!report.ok());
        CHECK(has_issue(report, "target"));
        CHECK(contains(issue_message(report, "target"),
                       "EFI/BOOT/BOOTX64.EFI"));
    }

    {
        // Hybrid solo describe la imagen; no es un destino de extracción.
        const MediaConfig config = make_media(
            PrepMode::IsoExtract, PartitionScheme::Mbr,
            FirmwareTarget::Hybrid);
        const ValidationReport report =
            booteable::validate_media_config(config, make_iso());
        CHECK(!report.ok());
        CHECK(has_issue(report, "target"));
        CHECK_EQ(issue_message(report, "target"),
                 std::string("En extracción elegí BIOS o UEFI."));
    }

    {
        // UDF se detecta, pero no se extrae.
        MediaConfig config = make_media();
        ImageInfo image = make_iso(BootSupport::Uefi);
        image.kind = ImageKind::Udf;
        image.has_iso9660 = false;
        image.has_joliet = false;
        image.has_udf = true;
        image.efi_loader_path.clear();
        const ValidationReport report =
            booteable::validate_media_config(config, image);
        CHECK(!report.ok());
        CHECK(has_issue(report, "image.kind"));
        CHECK_EQ(issue_message(report, "image.kind"),
                 std::string("La extracción UDF no está soportada; usá "
                             "escritura en bruto."));
    }

    {
        // Raw acepta una imagen desconocida mientras entre en el destino.
        MediaConfig config = make_media(PrepMode::Raw, PartitionScheme::Mbr,
                                        FirmwareTarget::Bios,
                                        FileSystemKind::Fat16);
        ImageInfo image;
        image.path = "build/unknown.img";
        image.size_bytes = 100ull * 1024ull * 1024ull;
        image.kind = ImageKind::Unknown;
        CHECK(booteable::validate_media_config(config, image).ok());
    }

    {
        // Una imagen GPT exige un destino del mismo tamaño.
        MediaConfig config =
            make_media(PrepMode::Raw, PartitionScheme::Gpt,
                       FirmwareTarget::Uefi, FileSystemKind::Fat32,
                       2ull * 1024ull * 1024ull * 1024ull);
        ImageInfo image;
        image.path = "build/gpt.img";
        image.size_bytes = 1ull * 1024ull * 1024ull * 1024ull;
        image.kind = ImageKind::RawGpt;
        image.requires_exact_size = true;
        const ValidationReport report =
            booteable::validate_media_config(config, image);
        CHECK(!report.ok());
        CHECK(has_issue(report, "image.size_bytes"));
        CHECK_EQ(issue_message(report, "image.size_bytes"),
                 std::string("La imagen GPT exige un destino del mismo "
                             "tamaño."));

        config.device.size_bytes = image.size_bytes;
        CHECK(booteable::validate_media_config(config, image).ok());
    }

    {
        const MediaConfig config =
            make_media(PrepMode::Raw, PartitionScheme::Mbr,
                       FirmwareTarget::Uefi, FileSystemKind::Fat32,
                       64ull * 1024ull * 1024ull);
        ImageInfo image;
        image.path = "build/large.img";
        image.size_bytes = 128ull * 1024ull * 1024ull;
        image.kind = ImageKind::RawMbr;
        const ValidationReport report =
            booteable::validate_media_config(config, image);
        CHECK(!report.ok());
        CHECK(has_issue(report, "image.size_bytes"));
        CHECK(contains(issue_message(report, "image.size_bytes"),
                       "La imagen mide"));
    }

    {
        // El builtin no depende de la imagen elegida: una ISO de 5 GiB no
        // agranda la geometría P1 ni hace fallar un destino de 128 MiB.
        const MediaConfig config = make_media(
            PrepMode::Builtin, PartitionScheme::Gpt, FirmwareTarget::Uefi,
            FileSystemKind::Fat32, 128ull * 1024ull * 1024ull);
        const ImageInfo image =
            make_iso(BootSupport::Bios | BootSupport::Uefi,
                     5ull * 1024ull * 1024ull * 1024ull);
        CHECK(booteable::validate_media_config(config, image).ok());
    }

    {
        // Tampoco una imagen diminuta puede hacer pasar un destino que no
        // entra en la geometría P1.
        const MediaConfig config = make_media(
            PrepMode::Builtin, PartitionScheme::Gpt, FirmwareTarget::Uefi,
            FileSystemKind::Fat32, 1024ull * 1024ull);
        const ImageInfo image =
            make_iso(BootSupport::Uefi, 1024ull * 1024ull);
        const ValidationReport report =
            booteable::validate_media_config(config, image);
        CHECK(!report.ok());
        CHECK(has_issue(report, "capacity"));
        CHECK(contains(issue_message(report, "capacity"), "64.0 MiB"));
    }

    {
        // La lista de archivos evita rechazar una ISO que no cabe entera si
        // el contenido extraído sí entra en el destino.
        const MediaConfig config = make_media(
            PrepMode::IsoExtract, PartitionScheme::Gpt, FirmwareTarget::Uefi,
            FileSystemKind::Fat32, 8ull * 1024ull * 1024ull * 1024ull);
        const ImageInfo image = make_iso(
            BootSupport::Uefi, 8500ull * 1024ull * 1024ull);
        const std::vector<MediaFile> files{
            MediaFile{"payload.bin", 3ull * 1024ull * 1024ull * 1024ull, 0,
                      {}}};
        CHECK(booteable::validate_media_config(config, image, files).ok());
    }

    {
        // El límite de 4 GiB − 1 por archivo se aplica al validar con la lista
        // completa, no solo al estimar por separado.
        const MediaConfig config = make_media(
            PrepMode::IsoExtract, PartitionScheme::Gpt, FirmwareTarget::Uefi,
            FileSystemKind::Fat32, 16ull * 1024ull * 1024ull * 1024ull);
        const ImageInfo image = make_iso(
            BootSupport::Uefi, 5ull * 1024ull * 1024ull * 1024ull);
        const std::vector<MediaFile> files{MediaFile{
            "big.bin", booteable::kFatMaxFileBytes + 1, 0, {}}};
        const ValidationReport report =
            booteable::validate_media_config(config, image, files);
        CHECK(!report.ok());
        CHECK(has_issue(report, "capacity"));
        CHECK(contains(issue_message(report, "capacity"), "big.bin"));
        CHECK(contains(issue_message(report, "capacity"), "4 GiB − 1"));
    }

    {
        // Capacidades: la ISO doble ofrece extracción y ambos destinos.
        const MediaConfig config = make_media();
        const ImageInfo image = make_iso();
        const booteable::CapabilityReport caps =
            booteable::capabilities(image, config);
        CHECK(caps.raw);
        CHECK(caps.iso_extract);
        CHECK(has_scheme(caps, PartitionScheme::Gpt));
        CHECK(has_scheme(caps, PartitionScheme::Mbr));
        CHECK(has_target(caps, FirmwareTarget::Uefi));
        CHECK(has_target(caps, FirmwareTarget::Bios));
        CHECK(has_fs(caps, FileSystemKind::Fat32));
        CHECK(has_fs(caps, FileSystemKind::Fat16));
        CHECK(caps.reasons.empty());
    }

    {
        // Con BIOS seleccionado, GPT no se ofrece y se explica el motivo.
        const MediaConfig config = make_media(
            PrepMode::IsoExtract, PartitionScheme::Mbr, FirmwareTarget::Bios);
        const booteable::CapabilityReport caps =
            booteable::capabilities(make_iso(), config);
        CHECK(caps.iso_extract);
        CHECK(!has_scheme(caps, PartitionScheme::Gpt));
        CHECK(has_scheme(caps, PartitionScheme::Mbr));
        CHECK(!caps.reasons.empty());
    }

    {
        // UDF-only no ofrece extracción, pero sí raw.
        MediaConfig config = make_media();
        ImageInfo image = make_iso(BootSupport::Uefi);
        image.kind = ImageKind::Udf;
        image.has_iso9660 = false;
        image.has_udf = true;
        const booteable::CapabilityReport caps =
            booteable::capabilities(image, config);
        CHECK(caps.raw);
        CHECK(!caps.iso_extract);
        CHECK(!caps.reasons.empty());
    }

    {
        // Una etiqueta inválida se rechaza también en extracción.
        MediaConfig config = make_media();
        config.format.volume_label = "booteable";
        const ValidationReport report =
            booteable::validate_media_config(config, make_iso());
        CHECK(!report.ok());
        CHECK(has_issue(report, "format.volume_label"));
    }

    {
        // Un clúster explícito inválido se rechaza.
        MediaConfig config = make_media();
        config.format.cluster_bytes = 1000;
        const ValidationReport report =
            booteable::validate_media_config(config, make_iso());
        CHECK(!report.ok());
        CHECK(has_issue(report, "format.cluster_bytes"));
    }

    {
        // Sin confirmación no se puede iniciar.
        MediaConfig config = make_media();
        config.overwrite_confirmed = false;
        const ValidationReport report =
            booteable::validate_media_config(config, make_iso());
        CHECK(!report.ok());
        CHECK(has_issue(report, "overwrite_confirmed"));
    }
}
