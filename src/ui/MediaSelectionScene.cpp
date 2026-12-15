#include "ui/MediaSelectionScene.hpp"

#include <string>
#include <utility>

#include "ui/MediaApp.hpp"

namespace booteable::ui {
namespace {

using guayaba::Button;
using guayaba::HBox;
using guayaba::Label;
using guayaba::LineEdit;
using guayaba::ListView;
using guayaba::NodeRef;
using guayaba::PanelContainer;
using guayaba::SplitContainer;
using guayaba::VBox;

} // namespace

void bind_media_selection_scene(NodeRef<PanelContainer> root,
                                MediaSelectionSceneWidgets& widgets,
                                MediaApp& app) {
    widgets.panel = root;
    NodeRef<VBox> layout = root->get_node<VBox>("selection_layout");

    widgets.split = layout->get_node<SplitContainer>("selection_split");

    widgets.devices_panel =
        widgets.split->get_node<PanelContainer>("selection_devices");
    NodeRef<VBox> devices_layout =
        widgets.devices_panel->get_node<VBox>("selection_devices_layout");
    widgets.devices_count = devices_layout->get_node<Label>("devices_count");
    widgets.device_list = devices_layout->get_node<ListView>("device_list");

    widgets.options_panel =
        widgets.split->get_node<PanelContainer>("selection_options");
    NodeRef<VBox> options_layout =
        widgets.options_panel->get_node<VBox>("selection_options_layout");
    widgets.source_directory =
        options_layout->get_node<Label>("source_directory");
    widgets.source_list = options_layout->get_node<ListView>("source_list");
    NodeRef<HBox> fields =
        options_layout->get_node<HBox>("selection_fields");
    widgets.image_edit = fields->get_node<LineEdit>("image_edit");
    widgets.label_edit = fields->get_node<LineEdit>("label_edit");
    widgets.option_list = options_layout->get_node<ListView>("option_list");
    widgets.capacity = options_layout->get_node<Label>("selection_capacity");

    widgets.warning = layout->get_node<Label>("selection_warning");

    NodeRef<HBox> buttons = layout->get_node<HBox>("selection_buttons");
    widgets.inspect = buttons->get_node<Button>("selection_inspect");
    widgets.prepare = buttons->get_node<Button>("selection_prepare");

    widgets.device_list->connect_signal<int>(
        "selection_changed", [&app](int index) { app.select_device(index); });
    widgets.device_list->connect_signal<int>(
        "item_activated", [&app](int) { app.focus_source_list(); });
    widgets.source_list->connect_signal<int>(
        "selection_changed", [&app](int index) { app.select_source(index); });
    widgets.source_list->connect_signal<int>(
        "item_activated", [&app](int) { app.activate_source(); });
    widgets.image_edit->connect_signal<std::string>(
        "text_changed", [&app](const std::string& text) {
            app.set_image_path(text);
        });
    widgets.image_edit->connect_signal<std::string>(
        "text_submitted",
        [&app](const std::string& text) { app.submit_path(text); });
    widgets.label_edit->connect_signal<std::string>(
        "text_changed",
        [&app](const std::string& text) { app.set_volume_label(text); });
    widgets.label_edit->connect_signal<std::string>(
        "text_submitted",
        [&app](const std::string&) { app.focus_options(); });
    widgets.option_list->connect_signal<int>(
        "selection_changed",
        [&app](int index) { app.select_option(index); });
    widgets.option_list->connect_signal<int>(
        "item_activated", [&app](int) { app.change_option(1); });

    widgets.inspect->connect_signal("clicked", [&app] { app.inspect_image(); });
    widgets.prepare->connect_signal("clicked",
                                    [&app] { app.request_prepare(); });
}

void refresh_media_selection_scene(MediaSelectionSceneWidgets& widgets,
                                   const MediaSelectionView& view) {
    widgets.device_list->set_items(view.devices);
    widgets.device_list->set_selected(view.selected_device);
    widgets.devices_count->set_text("USB detectadas: " +
                                    std::to_string(view.devices.size()));

    widgets.source_directory->set_text(view.source_directory);
    widgets.source_list->set_items(view.sources);
    widgets.source_list->set_selected(view.selected_source);

    if (widgets.image_edit->get_text() != view.image_path) {
        widgets.image_edit->set_text(view.image_path);
    }
    if (widgets.label_edit->get_text() != view.label) {
        widgets.label_edit->set_text(view.label);
    }

    widgets.option_list->set_items(view.options);
    widgets.option_list->clear_item_colors();
    for (std::size_t index = 0; index < view.option_enabled.size(); ++index) {
        if (!view.option_enabled[index]) {
            widgets.option_list->set_item_color(
                static_cast<int>(index),
                guayaba::Color::from_name("BRIGHT_BLACK"));
        }
    }
    widgets.option_list->set_selected(view.selected_option);

    widgets.capacity->set_text(view.capacity);
    widgets.warning->set_text(view.warning);
    widgets.warning->set_text_color(view.warning_color);

    widgets.inspect->set_disabled(view.inspect_disabled);
    widgets.prepare->set_text(view.prepare_text);
    widgets.prepare->set_disabled(view.prepare_disabled);
}

} // namespace booteable::ui
