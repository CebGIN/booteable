// Flujo headless de la UI simple de la parte 2: selección, inspección,
// opciones dinámicas, confirmación, pausa antes de escribir, cancelación y
// resultado. Usa FakePrepController: no toca hardware.

#include <cstddef>
#include <memory>
#include <string>

#include <guayaba/Guayaba.hpp>

#include "app/FakePrepController.hpp"
#include "ui/MediaApp.hpp"
#include "ui/UiFormat.hpp"
#include "TestHarness.hpp"

namespace {

using booteable::BootSupport;
using booteable::FakePrepController;
using booteable::FileSystemKind;
using booteable::FirmwareTarget;
using booteable::ImageInfo;
using booteable::ImageKind;
using booteable::ui::MediaApp;
using booteable::ui::MediaScreen;
using booteable::PartitionScheme;
using booteable::PrepMode;
using booteable::PrepOutcome;
using booteable::PrepStage;
using booteable::SafetyVerdict;
using guayaba::Key;
using guayaba::Rect;
using guayaba::Vec2;

constexpr std::uint64_t kMib = 1024ull * 1024ull;

ImageInfo make_iso(const std::string& path, bool bios, bool uefi,
                   std::uint64_t size_bytes = 800ull * kMib) {
    ImageInfo image;
    image.path = path;
    image.size_bytes = size_bytes;
    image.kind = ImageKind::Iso9660;
    image.has_iso9660 = true;
    image.has_joliet = true;
    if (bios) {
        image.boot |= BootSupport::Bios;
        image.bios_loader_path = "isolinux.bin";
    }
    if (uefi) {
        image.boot |= BootSupport::Uefi;
        image.efi_loader_path = "EFI/BOOT/BOOTX64.EFI";
    }
    return image;
}

ImageInfo make_raw(const std::string& path, std::uint64_t size_bytes) {
    ImageInfo image;
    image.path = path;
    image.size_bytes = size_bytes;
    image.kind = ImageKind::RawMbr;
    image.detected_scheme = PartitionScheme::Mbr;
    return image;
}

std::unique_ptr<guayaba::Node> layout(MediaApp& app, int width, int height) {
    auto root = app.build();
    root->update_layout(Rect::from_size(Vec2{width, height}));
    return root;
}

void use_iso(MediaApp& app, FakePrepController& controller,
             const ImageInfo& image) {
    controller.set_image_info(image);
    app.set_image_path(image.path);
    app.inspect_image();
    CHECK(app.state().image_inspected);
}

void select_extract(MediaApp& app) {
    app.select_option(0);
    app.change_option(1);
    CHECK_EQ(app.state().mode, PrepMode::IsoExtract);
}

void reach_writing(FakePrepController& controller, MediaApp& app) {
    for (int step = 0; step < 3; ++step) {
        controller.advance();
        app.tick();
    }
    CHECK_EQ(app.state().progress.stage, PrepStage::Writing);
}

void test_selection_layouts() {
    FakePrepController controller;
    MediaApp app(controller);
    auto root = layout(app, 80, 24);
    CHECK(root != nullptr);
    CHECK(app.state().screen == MediaScreen::Selection);
    CHECK_EQ(app.device_list()->item_count(), std::size_t{4});
    CHECK_EQ(app.option_list()->item_count(), std::size_t{6});
    CHECK(app.image_edit().is_valid());
    CHECK(app.label_edit().is_valid());
    CHECK(app.split()->get_orientation() ==
          guayaba::SplitOrientation::HorizontalDivider);

    CHECK(app.selection_panel()->get_rect().right() <= 80);
    CHECK(app.selection_panel()->get_rect().bottom() <= 24);
    CHECK(app.prepare_button()->get_rect().right() <= 80);
    CHECK(app.prepare_button()->get_rect().bottom() <= 24);
    CHECK(app.image_edit()->get_rect().right() <= 80);
    CHECK(app.option_list()->get_rect().right() <= 80);

    guayaba::ConsoleRenderer renderer(Vec2{80, 24}, nullptr);
    root->draw(renderer, Rect::from_size(Vec2{80, 24}));

    auto wide = layout(app, 120, 40);
    CHECK(wide != nullptr);
    CHECK(app.split()->get_orientation() ==
          guayaba::SplitOrientation::VerticalDivider);
    CHECK(app.selection_panel()->get_rect().right() <= 120);
    CHECK(app.selection_panel()->get_rect().bottom() <= 40);
    wide->draw(renderer, Rect::from_size(Vec2{120, 40}));
}

void test_inspection_unlocks_extract_options() {
    FakePrepController controller;
    MediaApp app(controller);
    auto root = layout(app, 80, 24);
    CHECK(root != nullptr);

    use_iso(app, controller, make_iso("/tmp/fedora.iso", true, true));
    CHECK_EQ(app.state().image.kind, ImageKind::Iso9660);
    CHECK(app.state().capabilities.iso_extract);
    CHECK(app.state().capacity.ok);
    CHECK(app.state().validation.ok());
    CHECK(app.state().status.find("Imagen inspeccionada") != std::string::npos);

    select_extract(app);
    const std::vector<std::string> rows = app.option_list()->get_items();
    CHECK(rows[0].find("Extraer ISO") != std::string::npos);
    CHECK(rows[1].find("GPT") != std::string::npos);
    CHECK(rows[2].find("UEFI") != std::string::npos);
    CHECK(rows[3].find("FAT32") != std::string::npos);
    CHECK(!app.prepare_button()->is_disabled());
    CHECK(app.selection_capacity()->get_text().find("requiere") !=
          std::string::npos);
}

void test_raw_disables_structure_and_confirm_summary() {
    FakePrepController controller;
    MediaApp app(controller);
    auto root = layout(app, 80, 24);
    CHECK(root != nullptr);

    controller.set_image_info(make_raw("/tmp/disk.img", 64ull * kMib));
    app.set_image_path("/tmp/disk.img");
    app.inspect_image();
    CHECK_EQ(app.state().mode, PrepMode::Raw);
    CHECK(!app.state().capabilities.iso_extract);

    const std::vector<std::string> rows = app.option_list()->get_items();
    CHECK(rows[0].find("Raw") != std::string::npos);
    CHECK(rows[1].find("lo define la imagen") != std::string::npos);
    CHECK(rows[2].find("raw") != std::string::npos);
    CHECK(rows[3].find("raw") != std::string::npos);

    const PartitionScheme before = app.state().scheme;
    app.select_option(1);
    app.change_option(1);
    CHECK_EQ(app.state().scheme, before);

    app.request_prepare();
    CHECK(app.state().screen == MediaScreen::Confirm);
    CHECK(app.confirm_config()->get_text().find("Modo: Raw") !=
          std::string::npos);
    CHECK(app.confirm_format()->get_text().find("tal cual") !=
          std::string::npos);
    CHECK(app.confirm_image()->get_text().find("/tmp/disk.img") !=
          std::string::npos);
}

void test_capacity_rejection_stays_in_selection() {
    FakePrepController controller;
    MediaApp app(controller);
    auto root = layout(app, 80, 24);
    CHECK(root != nullptr);

    controller.set_image_info(make_raw("/tmp/huge.img", 32ull * 1024ull * kMib));
    app.set_image_path("/tmp/huge.img");
    app.inspect_image();

    CHECK(!app.state().validation.ok());
    CHECK(app.prepare_button()->is_disabled());
    CHECK(app.selection_warning()->get_text().find("imagen mide") !=
          std::string::npos);

    app.request_prepare();
    CHECK(app.state().screen == MediaScreen::Selection);
    CHECK(app.state().status.find("imagen mide") != std::string::npos);
}

void test_target_and_scheme_compatibility_reasons() {
    FakePrepController controller;
    MediaApp app(controller);
    auto root = layout(app, 80, 24);
    CHECK(root != nullptr);

    use_iso(app, controller, make_iso("/tmp/uefi-only.iso", false, true));
    select_extract(app);
    CHECK_EQ(app.state().target, FirmwareTarget::Uefi);
    CHECK_EQ(app.state().capabilities.targets.size(), std::size_t{1});
    CHECK(app.option_list()->get_items()[2].find("no disponible") !=
          std::string::npos);
    CHECK(app.option_list()->get_items()[2].find("isolinux") !=
          std::string::npos);

    FakePrepController bios_controller;
    MediaApp bios_app(bios_controller);
    auto bios_root = layout(bios_app, 80, 24);
    CHECK(bios_root != nullptr);
    use_iso(bios_app, bios_controller,
            make_iso("/tmp/bios-only.iso", true, false));
    select_extract(bios_app);
    CHECK_EQ(bios_app.state().target, FirmwareTarget::Bios);
    CHECK_EQ(bios_app.state().scheme, PartitionScheme::Mbr);
    const std::string scheme_row = bios_app.option_list()->get_items()[1];
    CHECK(scheme_row.find("MBR") != std::string::npos);
    CHECK(scheme_row.find("GPT") != std::string::npos);
    CHECK(scheme_row.find("BIOS") != std::string::npos);
}

void test_validation_updates_when_device_changes() {
    FakePrepController controller;
    MediaApp app(controller);
    auto root = layout(app, 80, 24);
    CHECK(root != nullptr);

    use_iso(app, controller, make_iso("/tmp/big.iso", true, true,
                                      3ull * 1024ull * kMib));
    app.select_device(0);
    CHECK(app.state().validation.ok());
    CHECK(!app.prepare_button()->is_disabled());

    app.select_device(1); // USB de 2 GiB: la ISO de 3 GiB no entra.
    CHECK_EQ(app.state().device_index, std::size_t{1});
    CHECK(!app.state().validation.ok());
    CHECK(app.prepare_button()->is_disabled());
    CHECK(app.selection_warning()->get_text().find("imagen mide") !=
          std::string::npos);

    app.select_device(0);
    CHECK(app.state().validation.ok());
    CHECK(!app.prepare_button()->is_disabled());
}

void test_confirmation_requires_checkbox_and_cancel_is_incomplete() {
    FakePrepController controller;
    controller.set_manual_steps(true);
    MediaApp app(controller);
    auto root = layout(app, 80, 24);
    CHECK(root != nullptr);

    use_iso(app, controller, make_iso("/tmp/fedora.iso", true, true));
    select_extract(app);
    app.request_prepare();
    CHECK(app.state().screen == MediaScreen::Confirm);
    CHECK(app.confirm_image()->get_text().find("/tmp/fedora.iso") !=
          std::string::npos);
    CHECK(app.confirm_config()->get_text().find("Extraer ISO") !=
          std::string::npos);
    CHECK(app.confirm_capacity()->get_text().find("requiere") !=
          std::string::npos);

    app.accept_confirmation();
    CHECK(app.state().screen == MediaScreen::Confirm);
    CHECK(app.confirm_status()->get_text().find("casilla") != std::string::npos);

    app.set_confirmed(true);
    CHECK(app.confirm_checkbox()->is_checked());
    app.accept_confirmation();
    CHECK(app.state().screen == MediaScreen::Progress);

    reach_writing(controller, app);
    app.cancel_preparation();
    CHECK(app.result_ready());
    CHECK(app.state().result.outcome == PrepOutcome::Incomplete);
    CHECK_EQ(app.progress_title()->get_text(), std::string("INCOMPLETO"));
    CHECK(app.progress_result()->get_text().find("Etapa final") !=
          std::string::npos);

    app.advance();
    CHECK(app.state().screen == MediaScreen::Selection);
}

void test_verified_flow_with_pause_before_write() {
    FakePrepController controller;
    controller.set_manual_steps(true);
    controller.set_wait_before_write(true);
    MediaApp app(controller);
    auto root = layout(app, 80, 24);
    CHECK(root != nullptr);

    use_iso(app, controller, make_iso("/tmp/fedora.iso", true, true));
    select_extract(app);
    app.request_prepare();
    app.set_confirmed(true);
    app.accept_confirmation();
    CHECK(app.state().screen == MediaScreen::Progress);
    CHECK(app.state().progress.waiting);
    CHECK(controller.waiting_for_continue());
    CHECK_EQ(app.continue_button()->get_text(),
             std::string("[ Continuar y escribir ]"));
    CHECK(!app.continue_button()->is_disabled());

    app.advance();
    CHECK(!controller.waiting_for_continue());
    CHECK(!app.state().progress.waiting);

    for (int step = 0; step < 6; ++step) {
        controller.advance();
        app.tick();
    }
    CHECK(app.result_ready());
    CHECK(app.state().result.outcome == PrepOutcome::Verified);
    CHECK_EQ(app.progress_title()->get_text(), std::string("VERIFICADO"));
    CHECK_EQ(app.progress_bar()->get_value(), 100.0);

    app.advance();
    CHECK(app.state().screen == MediaScreen::Selection);
}

void test_layouts_after_confirm_and_result() {
    FakePrepController controller;
    controller.set_manual_steps(true);
    MediaApp app(controller);
    auto root = layout(app, 80, 24);
    CHECK(root != nullptr);

    use_iso(app, controller, make_iso("/tmp/fedora.iso", true, true));
    select_extract(app);
    app.request_prepare();
    root->update_layout(Rect::from_size(Vec2{80, 24}));
    CHECK(!app.selection_panel()->is_visible());
    CHECK(app.confirm_panel()->is_visible());
    CHECK(app.confirm_panel()->get_rect().right() <= 80);
    CHECK(app.confirm_panel()->get_rect().bottom() <= 24);

    app.set_confirmed(true);
    app.accept_confirmation();
    root->update_layout(Rect::from_size(Vec2{80, 24}));
    CHECK(!app.confirm_panel()->is_visible());
    CHECK(app.progress_panel()->is_visible());
    CHECK(app.progress_panel()->get_rect().right() <= 80);
    CHECK(app.progress_panel()->get_rect().bottom() <= 24);
    CHECK(app.cancel_button()->get_rect().right() <= 80);
    CHECK(app.cancel_button()->get_rect().bottom() <= 24);
}

void test_options_change_confirmation() {
    FakePrepController controller;
    MediaApp app(controller);
    auto root = layout(app, 80, 24);
    CHECK(root != nullptr);

    use_iso(app, controller, make_iso("/tmp/fedora.iso", true, true));
    select_extract(app);

    app.select_option(1); // Esquema
    app.change_option(1);
    CHECK_EQ(app.state().scheme, PartitionScheme::Mbr);

    app.select_option(3); // Sistema de archivos
    app.change_option(1);
    CHECK_EQ(app.state().filesystem, FileSystemKind::Fat16);

    app.select_option(4); // Clúster
    for (int step = 0; step < 7; ++step) {
        app.change_option(1);
    }
    CHECK_EQ(app.state().format.cluster_bytes, 32768u);

    app.select_option(5); // Rápido / completo
    app.change_option(1);
    CHECK(!app.state().format.quick);

    app.request_prepare();
    CHECK(app.state().screen == MediaScreen::Confirm);
    CHECK(app.confirm_config()->get_text().find("MBR") != std::string::npos);
    CHECK(app.confirm_config()->get_text().find("FAT16") != std::string::npos);
    CHECK(app.confirm_format()->get_text().find("32.0 KiB") !=
          std::string::npos);
    CHECK(app.confirm_format()->get_text().find("Completo") !=
          std::string::npos);
}

void test_keyboard_navigation_and_focus() {
    FakePrepController controller;
    MediaApp app(controller);
    auto root = layout(app, 80, 24);
    CHECK(root != nullptr);

    use_iso(app, controller, make_iso("/tmp/fedora.iso", true, true));
    select_extract(app);

    app.select_option(2);
    app.option_list()->grab_focus();
    app.handle_key(Key::LEFT);
    CHECK(app.state().target == FirmwareTarget::Uefi ||
          app.state().target == FirmwareTarget::Bios);
    app.handle_key(Key::RIGHT);
    CHECK(app.state().screen == MediaScreen::Selection);

    app.handle_key(Key::DOWN);
    CHECK_EQ(app.state().option_index, std::size_t{3});
    app.handle_key(Key::UP);
    CHECK_EQ(app.state().option_index, std::size_t{2});

    app.handle_key(Key::TAB);
    CHECK(app.state().screen == MediaScreen::Selection);
}

// WP16: el formateador de la UI debe reconocer las seis etapas nuevas de WP13.
// Sin este mapeo la pantalla de progreso mostraba "Desconocido" o se quedaba
// en el paso equivocado del wizard al extraer una ISO.
void test_p2_stage_labels_and_wizard_mapping() {
    using booteable::ui::progress_step;
    using booteable::ui::stage_label;
    using booteable::ui::WizardStep;
    using booteable::ui::wizard_step_for_stage;

    CHECK_EQ(stage_label(PrepStage::Inspecting),
             std::string("Inspeccionando la imagen"));
    CHECK_EQ(stage_label(PrepStage::Planning),
             std::string("Planificando el medio"));
    CHECK_EQ(stage_label(PrepStage::Partitioning),
             std::string("Planificando particiones y FAT"));
    CHECK_EQ(stage_label(PrepStage::Formatting),
             std::string("Formateando el volumen"));
    CHECK_EQ(stage_label(PrepStage::Copying),
             std::string("Copiando archivos"));
    CHECK_EQ(stage_label(PrepStage::ConfiguringBoot),
             std::string("Instalando el cargador de arranque"));

    // Las etapas P2 comparten el paso de construcción del wizard histórico:
    // una etapa anterior se ve completada mientras la UI escribe.
    CHECK_EQ(progress_step(PrepStage::Writing, PrepStage::Inspecting),
             std::string("[x] Inspeccionando la imagen"));
    CHECK_EQ(progress_step(PrepStage::Formatting, PrepStage::ConfiguringBoot),
             std::string("[>] Instalando el cargador de arranque"));
    CHECK_EQ(progress_step(PrepStage::Inspecting, PrepStage::Writing),
             std::string("[ ] Escribiendo la imagen"));

    CHECK(wizard_step_for_stage(PrepStage::Inspecting) == WizardStep::Detect);
    CHECK(wizard_step_for_stage(PrepStage::Planning) ==
          WizardStep::Partition);
    CHECK(wizard_step_for_stage(PrepStage::Partitioning) ==
          WizardStep::Partition);
    CHECK(wizard_step_for_stage(PrepStage::Formatting) == WizardStep::Format);
    CHECK(wizard_step_for_stage(PrepStage::Copying) == WizardStep::Format);
    CHECK(wizard_step_for_stage(PrepStage::ConfiguringBoot) ==
          WizardStep::Format);
}

} // namespace

void run_ui_flow_p2_tests() {
    test_selection_layouts();
    test_inspection_unlocks_extract_options();
    test_raw_disables_structure_and_confirm_summary();
    test_capacity_rejection_stays_in_selection();
    test_target_and_scheme_compatibility_reasons();
    test_validation_updates_when_device_changes();
    test_confirmation_requires_checkbox_and_cancel_is_incomplete();
    test_verified_flow_with_pause_before_write();
    test_layouts_after_confirm_and_result();
    test_options_change_confirmation();
    test_keyboard_navigation_and_focus();
    test_p2_stage_labels_and_wizard_mapping();
}
