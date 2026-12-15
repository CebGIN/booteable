// Validación headless de las escenas de la UI simple de la parte 2. Cada
// .gscene se parsea por separado y la composición se prueba a 80x24 y 120x40,
// los dos tamaños que exige WP14.

#include <string>
#include <vector>

#include <guayaba/Guayaba.hpp>

#include "app/FakePrepController.hpp"
#include "ui/MediaApp.hpp"
#include "ui/UiAssets.hpp"
#include "TestHarness.hpp"

namespace {

using booteable::FakePrepController;
using booteable::ImageInfo;
using booteable::ImageKind;
using booteable::ImageKind;
using booteable::ui::MediaApp;
using booteable::ui::MediaScreen;
using guayaba::Button;
using guayaba::CheckBox;
using guayaba::Control;
using guayaba::HBox;
using guayaba::Label;
using guayaba::LineEdit;
using guayaba::ListView;
using guayaba::PanelContainer;
using guayaba::ProgressBar;
using guayaba::Rect;
using guayaba::Vec2;

ImageInfo bootable_iso() {
    ImageInfo image;
    image.path = "/tmp/booteable-p2.iso";
    image.size_bytes = 256ull * 1024ull * 1024ull;
    image.kind = ImageKind::Iso9660;
    image.has_iso9660 = true;
    image.boot = booteable::BootSupport::Bios | booteable::BootSupport::Uefi;
    image.efi_loader_path = "EFI/BOOT/BOOTX64.EFI";
    image.bios_loader_path = "isolinux.bin";
    return image;
}

bool has_scene(const std::vector<booteable::ui::UiSceneSource>& sources,
               const std::string& name) {
    for (const booteable::ui::UiSceneSource& source : sources) {
        if (source.name == name) {
            return true;
        }
    }
    return false;
}

void test_scenes_parse_and_theme_has_line_edit() {
    const std::vector<booteable::ui::UiSceneSource> sources =
        booteable::ui::scene_sources();
    CHECK_EQ(sources.size(), std::size_t{9});
    CHECK(has_scene(sources, "shell"));
    CHECK(has_scene(sources, "rail"));
    CHECK(has_scene(sources, "media_select"));
    CHECK(has_scene(sources, "media_confirm"));
    CHECK(has_scene(sources, "media_progress"));

    for (const booteable::ui::UiSceneSource& source : sources) {
        const guayaba::SceneParseOptions options{std::string(source.source)};
        const guayaba::SceneParseResult parsed =
            guayaba::parse_scene(source.text, options);
        CHECK(parsed.ok());
        const std::vector<guayaba::SceneDiagnostic> diagnostics =
            guayaba::validate_scene(parsed.document, true,
                                    std::string(source.source));
        CHECK(!guayaba::has_error(diagnostics));
    }

    const guayaba::ThemeParseResult parsed = guayaba::parse_theme(
        booteable::ui::theme_text(),
        guayaba::SceneParseOptions{"booteable.gtheme"});
    CHECK(parsed.ok());
    const guayaba::ThemeBuildResult built =
        guayaba::build_theme(parsed.document);
    CHECK(built.ok());
    CHECK(built.theme->has_style("line_edit"));
}

void test_bundle_widgets() {
    booteable::ui::UiAssetBundle bundle = booteable::ui::build_ui_assets();
    CHECK_EQ(bundle.roots.size(), std::size_t{9});

    const auto shell = booteable::ui::take_root(bundle, "shell");
    CHECK(shell != nullptr);
    CHECK(shell->get_node<Control>("app_frame/rail_slot").is_valid());
    CHECK(shell->get_node<Control>("app_frame/shell/stage_slot").is_valid());
    CHECK(shell->get_node<Label>("app_frame/shell/status").is_valid());

    const auto select = booteable::ui::take_root(bundle, "media_select");
    CHECK(select != nullptr);
    CHECK(select->get_node<ListView>(
                       "selection_layout/selection_split/selection_devices/"
                       "selection_devices_layout/device_list")
              .is_valid());
    CHECK(select->get_node<ListView>(
                       "selection_layout/selection_split/selection_options/"
                       "selection_options_layout/source_list")
              .is_valid());
    CHECK(select->get_node<LineEdit>(
                       "selection_layout/selection_split/selection_options/"
                       "selection_options_layout/selection_fields/image_edit")
              .is_valid());
    CHECK(select->get_node<LineEdit>(
                       "selection_layout/selection_split/selection_options/"
                       "selection_options_layout/selection_fields/label_edit")
              .is_valid());
    CHECK(select->get_node<ListView>(
                       "selection_layout/selection_split/selection_options/"
                       "selection_options_layout/option_list")
              .is_valid());
    CHECK(select->get_node<Button>(
                       "selection_layout/selection_buttons/selection_inspect")
              .is_valid());
    CHECK(select->get_node<Button>(
                       "selection_layout/selection_buttons/selection_prepare")
              .is_valid());

    const auto confirm = booteable::ui::take_root(bundle, "media_confirm");
    CHECK(confirm != nullptr);
    CHECK(confirm->get_node<CheckBox>(
                       "media_confirm_layout/confirm_checkbox")
              .is_valid());
    CHECK(confirm->get_node<Button>(
                       "media_confirm_layout/confirm_buttons/confirm_apply")
              .is_valid());

    const auto progress = booteable::ui::take_root(bundle, "media_progress");
    CHECK(progress != nullptr);
    CHECK(progress->get_node<ProgressBar>(
                       "media_progress_layout/progress_bar")
              .is_valid());
    CHECK(progress->get_node<Button>(
                       "media_progress_layout/progress_buttons/progress_continue")
              .is_valid());
    CHECK(progress->get_node<Button>(
                       "media_progress_layout/progress_buttons/progress_cancel")
              .is_valid());
}

void check_layout(MediaApp& app, int width, int height,
                  guayaba::SplitOrientation expected) {
    auto root = app.build();
    CHECK(root != nullptr);
    root->update_layout(Rect::from_size(Vec2{width, height}));

    CHECK(app.selection_panel()->is_visible());
    CHECK(!app.confirm_panel()->is_visible());
    CHECK(!app.progress_panel()->is_visible());
    CHECK(app.selection_panel()->get_rect().right() <= width);
    CHECK(app.selection_panel()->get_rect().bottom() <= height);
    CHECK(app.device_list()->get_rect().right() <= width);
    CHECK(app.source_list()->get_rect().right() <= width);
    CHECK(app.rail()->is_visible());
    CHECK_EQ(app.rail_slot()->get_custom_minimum_size().x, 5);
    CHECK(app.image_edit()->get_rect().right() <= width);
    CHECK(app.label_edit()->get_rect().right() <= width);
    CHECK(app.option_list()->get_rect().right() <= width);
    CHECK(app.inspect_button()->get_rect().right() <= width);
    CHECK(app.prepare_button()->get_rect().right() <= width);
    CHECK(app.inspect_button()->get_rect().bottom() <= height);
    CHECK(app.prepare_button()->get_rect().bottom() <= height);
    CHECK(app.split()->get_orientation() == expected);

    guayaba::ConsoleRenderer renderer(Vec2{width, height}, nullptr);
    root->draw(renderer, Rect::from_size(Vec2{width, height}));
}

void test_layouts_at_80x24_and_120x40() {
    FakePrepController narrow_controller;
    MediaApp narrow(narrow_controller);
    check_layout(narrow, 80, 24,
                 guayaba::SplitOrientation::HorizontalDivider);

    FakePrepController wide_controller;
    MediaApp wide(wide_controller);
    check_layout(wide, 120, 40, guayaba::SplitOrientation::VerticalDivider);
}

void test_confirm_and_progress_fit_both_sizes() {
    FakePrepController controller;
    controller.set_manual_steps(true);
    MediaApp app(controller);
    auto root = app.build();

    controller.set_image_info(bootable_iso());
    app.set_image_path(bootable_iso().path);
    app.inspect_image();
    app.select_option(0);
    app.change_option(1);
    app.request_prepare();
    CHECK(app.state().screen == MediaScreen::Confirm);

    root->update_layout(Rect::from_size(Vec2{80, 24}));
    CHECK(app.confirm_panel()->is_visible());
    CHECK(app.confirm_panel()->get_rect().right() <= 80);
    CHECK(app.confirm_panel()->get_rect().bottom() <= 24);
    CHECK(app.confirm_checkbox()->get_rect().right() <= 80);
    CHECK(app.confirm_button()->get_rect().bottom() <= 24);

    app.set_confirmed(true);
    app.accept_confirmation();
    CHECK(app.state().screen == MediaScreen::Progress);
    root->update_layout(Rect::from_size(Vec2{120, 40}));
    CHECK(app.progress_panel()->is_visible());
    CHECK(app.progress_panel()->get_rect().right() <= 120);
    CHECK(app.progress_panel()->get_rect().bottom() <= 40);
    CHECK(app.continue_button()->get_rect().right() <= 120);
    CHECK(app.cancel_button()->get_rect().bottom() <= 40);

    guayaba::ConsoleRenderer renderer(Vec2{120, 40}, nullptr);
    root->draw(renderer, Rect::from_size(Vec2{120, 40}));
}

} // namespace

void run_ui_scene_p2_tests() {
    test_scenes_parse_and_theme_has_line_edit();
    test_bundle_widgets();
    test_layouts_at_80x24_and_120x40();
    test_confirm_and_progress_fit_both_sizes();
}
