#include "ui/MediaProgressScene.hpp"

#include <string>

#include "ui/MediaApp.hpp"

namespace booteable::ui {
namespace {

using guayaba::Button;
using guayaba::HBox;
using guayaba::Label;
using guayaba::NodeRef;
using guayaba::PanelContainer;
using guayaba::ProgressBar;
using guayaba::Spinner;
using guayaba::VBox;

} // namespace

void bind_media_progress_scene(NodeRef<PanelContainer> root,
                               MediaProgressSceneWidgets& widgets,
                               MediaApp& app) {
    widgets.panel = root;
    NodeRef<VBox> layout = root->get_node<VBox>("media_progress_layout");

    widgets.kicker = layout->get_node<Label>("progress_kicker");
    widgets.title = layout->get_node<Label>("progress_title");
    NodeRef<HBox> status_row =
        layout->get_node<HBox>("progress_status_row");
    widgets.spinner = status_row->get_node<Spinner>("progress_spinner");
    widgets.status = status_row->get_node<Label>("progress_status");
    widgets.bar = layout->get_node<ProgressBar>("progress_bar");
    widgets.detail = layout->get_node<Label>("progress_detail");
    widgets.result = layout->get_node<Label>("progress_result");
    widgets.hint = layout->get_node<Label>("progress_hint");

    NodeRef<HBox> buttons = layout->get_node<HBox>("progress_buttons");
    widgets.continue_button =
        buttons->get_node<Button>("progress_continue");
    widgets.cancel = buttons->get_node<Button>("progress_cancel");

    widgets.continue_button->connect_signal(
        "clicked", [&app] { app.advance(); });
    widgets.cancel->connect_signal(
        "clicked", [&app] { app.cancel_preparation(); });
}

void refresh_media_progress_scene(MediaProgressSceneWidgets& widgets,
                                  const MediaProgressView& view) {
    widgets.kicker->set_text(view.kicker);
    widgets.title->set_text(view.title);
    widgets.status->set_text(view.status);
    widgets.bar->set_value(view.percent);
    widgets.detail->set_text(view.detail);
    widgets.result->set_text(view.result);
    widgets.result->set_text_color(view.result_color);
    widgets.hint->set_text(view.hint);
    widgets.spinner->set_running(view.spinner_running);
    widgets.spinner->set_visible(view.spinner_running);
    widgets.continue_button->set_text(view.continue_text);
    widgets.continue_button->set_disabled(view.continue_disabled);
    widgets.cancel->set_disabled(view.cancel_disabled);
}

} // namespace booteable::ui
