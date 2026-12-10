#ifndef BOOTEABLE_UI_MEDIAPROGRESSSCENE_HPP
#define BOOTEABLE_UI_MEDIAPROGRESSSCENE_HPP

#include <string>

#include <guayaba/Guayaba.hpp>

namespace booteable::ui {

class MediaApp;

struct MediaProgressSceneWidgets {
    guayaba::NodeRef<guayaba::PanelContainer> panel;
    guayaba::NodeRef<guayaba::Label> kicker;
    guayaba::NodeRef<guayaba::Label> title;
    guayaba::NodeRef<guayaba::Label> status;
    guayaba::NodeRef<guayaba::Spinner> spinner;
    guayaba::NodeRef<guayaba::ProgressBar> bar;
    guayaba::NodeRef<guayaba::Label> detail;
    guayaba::NodeRef<guayaba::Label> result;
    guayaba::NodeRef<guayaba::Label> hint;
    guayaba::NodeRef<guayaba::Button> continue_button;
    guayaba::NodeRef<guayaba::Button> cancel;
};

struct MediaProgressView {
    std::string kicker;
    std::string title;
    std::string status;
    std::string detail;
    std::string result;
    std::string result_color = "BRIGHT_WHITE";
    std::string hint;
    std::string continue_text = "[ Continuar ]";
    double percent = 0.0;
    bool spinner_running = false;
    bool continue_disabled = true;
    bool cancel_disabled = true;
};

void bind_media_progress_scene(guayaba::NodeRef<guayaba::PanelContainer> root,
                               MediaProgressSceneWidgets& widgets,
                               MediaApp& app);

void refresh_media_progress_scene(MediaProgressSceneWidgets& widgets,
                                  const MediaProgressView& view);

} // namespace booteable::ui

#endif // BOOTEABLE_UI_MEDIAPROGRESSSCENE_HPP
