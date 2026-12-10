#include "ui/MediaConfirmScene.hpp"

#include <string>

#include "ui/MediaApp.hpp"

namespace booteable::ui {
namespace {

using guayaba::Button;
using guayaba::CheckBox;
using guayaba::HBox;
using guayaba::Label;
using guayaba::NodeRef;
using guayaba::PanelContainer;
using guayaba::VBox;

} // namespace

void bind_media_confirm_scene(NodeRef<PanelContainer> root,
                              MediaConfirmSceneWidgets& widgets,
                              MediaApp& app) {
    widgets.panel = root;
    NodeRef<VBox> layout = root->get_node<VBox>("media_confirm_layout");

    widgets.kicker = layout->get_node<Label>("confirm_kicker");
    widgets.device = layout->get_node<Label>("confirm_device");
    widgets.image = layout->get_node<Label>("confirm_image");
    widgets.config = layout->get_node<Label>("confirm_config");
    widgets.format = layout->get_node<Label>("confirm_format");
    widgets.capacity = layout->get_node<Label>("confirm_capacity");
    widgets.warning = layout->get_node<Label>("confirm_warning");
    widgets.checkbox = layout->get_node<CheckBox>("confirm_checkbox");
    widgets.status = layout->get_node<Label>("confirm_status");

    NodeRef<HBox> buttons = layout->get_node<HBox>("confirm_buttons");
    widgets.back = buttons->get_node<Button>("confirm_back");
    widgets.apply = buttons->get_node<Button>("confirm_apply");

    widgets.checkbox->connect_signal<bool>(
        "toggled", [&app](bool checked) { app.set_confirmed(checked); });
    widgets.back->connect_signal("clicked",
                                 [&app] { app.dismiss_confirmation(); });
    widgets.apply->connect_signal(
        "clicked", [&app] { app.accept_confirmation(); });
}

void refresh_media_confirm_scene(MediaConfirmSceneWidgets& widgets,
                                 const MediaConfirmView& view) {
    widgets.device->set_text(view.device);
    widgets.image->set_text(view.image);
    widgets.config->set_text(view.config);
    widgets.format->set_text(view.format);
    widgets.capacity->set_text(view.capacity);
    widgets.warning->set_text(view.warning);
    widgets.status->set_text(view.status);
    widgets.checkbox->set_checked(view.confirmed);
}

} // namespace booteable::ui
