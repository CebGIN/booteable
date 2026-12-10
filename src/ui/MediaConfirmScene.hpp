#ifndef BOOTEABLE_UI_MEDIACONFIRMSCENE_HPP
#define BOOTEABLE_UI_MEDIACONFIRMSCENE_HPP

#include <string>

#include <guayaba/Guayaba.hpp>

namespace booteable::ui {

class MediaApp;

struct MediaConfirmSceneWidgets {
    guayaba::NodeRef<guayaba::PanelContainer> panel;
    guayaba::NodeRef<guayaba::Label> kicker;
    guayaba::NodeRef<guayaba::Label> device;
    guayaba::NodeRef<guayaba::Label> image;
    guayaba::NodeRef<guayaba::Label> config;
    guayaba::NodeRef<guayaba::Label> format;
    guayaba::NodeRef<guayaba::Label> capacity;
    guayaba::NodeRef<guayaba::Label> warning;
    guayaba::NodeRef<guayaba::Label> status;
    guayaba::NodeRef<guayaba::CheckBox> checkbox;
    guayaba::NodeRef<guayaba::Button> back;
    guayaba::NodeRef<guayaba::Button> apply;
};

struct MediaConfirmView {
    std::string device;
    std::string image;
    std::string config;
    std::string format;
    std::string capacity;
    std::string warning;
    std::string status;
    bool confirmed = false;
};

void bind_media_confirm_scene(guayaba::NodeRef<guayaba::PanelContainer> root,
                              MediaConfirmSceneWidgets& widgets,
                              MediaApp& app);

void refresh_media_confirm_scene(MediaConfirmSceneWidgets& widgets,
                                 const MediaConfirmView& view);

} // namespace booteable::ui

#endif // BOOTEABLE_UI_MEDIACONFIRMSCENE_HPP
