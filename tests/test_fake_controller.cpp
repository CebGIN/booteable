#include "app/FakePrepController.hpp"

#include <cstddef>

#include "domain/Validation.hpp"
#include "TestHarness.hpp"

namespace {

using booteable::FakePrepController;
using booteable::PrepConfig;
using booteable::PrepOutcome;
using booteable::PrepStage;
using booteable::SafetyVerdict;
using booteable::FirmwareTarget;
using booteable::FileSystemKind;
using booteable::ImageInfo;
using booteable::ImageKind;
using booteable::MediaConfig;
using booteable::PartitionScheme;
using booteable::PrepMode;

PrepConfig valid_config(const booteable::DeviceInfo& device) {
    PrepConfig config;
    config.device = device;
    config.overwrite_confirmed = true;
    return config;
}

} // namespace

void run_fake_controller_tests() {
    FakePrepController controller;
    const auto devices = controller.devices();
    CHECK_EQ(devices.size(), std::size_t{4});

    {
        const auto report = controller.safety(devices[0]);
        CHECK(report.verdict == SafetyVerdict::AllowedWithWarning);
    }
    {
        const auto report = controller.safety(devices[1]);
        CHECK(report.verdict == SafetyVerdict::Allowed);
    }
    {
        const auto report = controller.safety(devices[2]);
        CHECK(report.verdict == SafetyVerdict::Rejected);
        CHECK(!report.reasons.empty());
    }
    {
        const auto report = controller.safety(devices[3]);
        CHECK(report.verdict == SafetyVerdict::Rejected);
    }

    {
        const PrepConfig config = valid_config(devices[0]);
        CHECK(controller.validate(config).ok());
        CHECK(!controller.running());
        CHECK(controller.start(config));
        CHECK(!controller.running());
        CHECK_EQ(controller.progress().stage, PrepStage::Done);
        CHECK_EQ(controller.progress().percent, 100);
        CHECK(controller.result().outcome == PrepOutcome::Verified);
        CHECK(controller.result().verified);
        CHECK(controller.result().synchronized);
    }

    {
        PrepConfig config = valid_config(devices[0]);
        config.overwrite_confirmed = false;
        CHECK(!controller.start(config));
        CHECK(controller.result().outcome == PrepOutcome::InvalidTarget);
        CHECK_EQ(controller.result().failed_stage, PrepStage::Validating);
    }

    {
        FakePrepController failing;
        const PrepConfig config = valid_config(devices[0]);
        failing.fail_next(PrepOutcome::DeviceError, PrepStage::Writing,
                          "falló la escritura");
        CHECK(!failing.start(config));
        CHECK(failing.result().outcome == PrepOutcome::DeviceError);
        CHECK_EQ(failing.result().failed_stage, PrepStage::Writing);
        CHECK(!failing.running());
    }

    {
        // El fake no debe aceptar un 4Kn por debajo del mínimo de FAT32.
        FakePrepController four_kn;
        PrepConfig config = valid_config(devices[0]);
        config.device.logical_sector = 4096;
        config.esp_bytes = 64ull * 1024ull * 1024ull;
        CHECK(!four_kn.start(config));
        CHECK(four_kn.result().outcome == PrepOutcome::InvalidTarget);
    }

    {
        // Exportación estándar: 64 MiB/512, sin depender de la USB elegida.
        FakePrepController exporting;
        PrepConfig config = valid_config(devices[0]);
        config.device.size_bytes = 32ull * 1024ull * 1024ull * 1024ull;
        std::string image_path;
        std::string error;
        CHECK(exporting.export_default_image(
            config, image_path, error, booteable::ExportGeometry::Standard));
        CHECK_EQ(exporting.last_export_geometry(),
                 booteable::ExportGeometry::Standard);
        CHECK_EQ(exporting.last_export().device.size_bytes,
                 booteable::kMib * 64ull);
        CHECK_EQ(exporting.last_export().device.logical_sector, 512u);
        CHECK(image_path.find("64mib") != std::string::npos);

        // Exportación seleccionada: conserva la geometría del destino.
        PrepConfig selected = valid_config(devices[0]);
        CHECK(exporting.export_default_image(
            selected, image_path, error, booteable::ExportGeometry::Selected));
        CHECK_EQ(exporting.last_export_geometry(),
                 booteable::ExportGeometry::Selected);
        CHECK_EQ(exporting.last_export().device.size_bytes,
                 devices[0].size_bytes);
        CHECK(image_path.find("booteable-export-sdb") != std::string::npos);
    }

    {
        // Adaptación P2: inspección fijada por la prueba, capacidades y flujo.
        FakePrepController media_controller;
        ImageInfo image;
        image.path = "build/test-linux.iso";
        image.size_bytes = 700ull * 1024ull * 1024ull;
        image.kind = ImageKind::Iso9660;
        image.has_iso9660 = true;
        image.boot = booteable::BootSupport::Bios |
                     booteable::BootSupport::Uefi;
        media_controller.set_image_info(image);

        std::string error;
        const ImageInfo inspected =
            media_controller.inspect_image(image.path, error);
        CHECK(error.empty());
        CHECK_EQ(inspected.size_bytes, image.size_bytes);

        MediaConfig config;
        config.device = devices[0];
        config.image_path = image.path;
        config.mode = PrepMode::IsoExtract;
        config.scheme = PartitionScheme::Mbr;
        config.target = FirmwareTarget::Bios;
        config.fs = FileSystemKind::Fat16;
        config.format.volume_label = "BOOTLAB";
        config.overwrite_confirmed = true;

        CHECK(media_controller.validate_media(config, image).ok());
        const auto caps = media_controller.capabilities(image, config);
        CHECK(caps.iso_extract);
        CHECK(media_controller.estimate(config, image).ok);
        CHECK(media_controller.start_media(config));
        CHECK(media_controller.result().verified);
        CHECK(media_controller.has_media());
        CHECK_EQ(media_controller.last_media().mode, PrepMode::IsoExtract);
    }

    {
        // Los candidatos se comparan por componentes de ruta, no por prefijos
        // de texto: /media/usb2 no es un hijo de /media/usb.
        FakePrepController controller;
        ImageInfo image;
        image.path = "/media/usb/test.iso";
        controller.set_image_info(image);

        const auto direct = controller.image_candidates("/media/usb");
        CHECK_EQ(direct.size(), static_cast<std::size_t>(1));
        CHECK_EQ(direct.front(), std::string("/media/usb/test.iso"));
        CHECK_EQ(controller.image_candidates("/media/usb/").size(),
                 static_cast<std::size_t>(1));
        CHECK(controller.image_candidates("/media/usb2").empty());
        CHECK(controller.image_candidates("/media").empty());
        CHECK(controller.image_candidates("").empty());

        ImageInfo nested;
        nested.path = "/media/usb/sub/test.iso";
        controller.set_image_info(nested);
        CHECK(controller.image_candidates("/media/usb").empty());
    }

    {
        // Navegador: fixture de directorios, errores y ayudas de ruta.
        FakePrepController controller;
        booteable::DirectoryEntry folder;
        folder.name = "isos";
        folder.path = "/media/usb/isos";
        folder.is_directory = true;
        booteable::DirectoryEntry image;
        image.name = "test.iso";
        image.path = "/media/usb/test.iso";
        image.size_bytes = 700ull * 1024ull * 1024ull;
        controller.set_directory_entries("/media/usb", {folder, image});
        controller.set_default_image_directory("/media/usb");

        std::string error;
        const auto entries = controller.browse_images("/media/usb", error);
        CHECK(error.empty());
        CHECK_EQ(entries.size(), std::size_t{2});
        CHECK(entries.front().is_directory);
        CHECK_EQ(entries.back().name, std::string("test.iso"));
        CHECK_EQ(entries.back().size_bytes, image.size_bytes);

        CHECK(controller.browse_images("/media/nope", error).empty());
        CHECK(!error.empty());
        CHECK(controller.browse_images("", error).empty());
        CHECK(!error.empty());

        CHECK_EQ(controller.default_image_directory(),
                 std::string("/media/usb"));
        CHECK(controller.is_directory("/media/usb"));
        CHECK(!controller.is_directory("/media/usb/test.iso"));
        CHECK_EQ(controller.parent_directory("/media/usb/isos"),
                 std::string("/media/usb"));
        CHECK_EQ(controller.parent_directory("/media"), std::string("/"));
        CHECK_EQ(controller.parent_directory("/"), std::string("/"));
    }
}
