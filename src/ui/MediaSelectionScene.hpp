#ifndef BOOTEABLE_UI_MEDIASELECTIONSCENE_HPP
#define BOOTEABLE_UI_MEDIASELECTIONSCENE_HPP

#include <string>
#include <vector>

#include <guayaba/Guayaba.hpp>

#include "domain/Types.hpp"

namespace booteable::ui {

class MediaApp;

struct MediaSelectionSceneWidgets {
    guayaba::NodeRef<guayaba::PanelContainer> panel;
    guayaba::NodeRef<guayaba::SplitContainer> split;
    guayaba::NodeRef<guayaba::PanelContainer> devices_panel;
    guayaba::NodeRef<guayaba::PanelContainer> options_panel;
    guayaba::NodeRef<guayaba::ListView> device_list;
    guayaba::NodeRef<guayaba::Label> devices_count;
    guayaba::NodeRef<guayaba::Label> source_directory;
    guayaba::NodeRef<guayaba::ListView> source_list;
    guayaba::NodeRef<guayaba::LineEdit> image_edit;
    guayaba::NodeRef<guayaba::LineEdit> label_edit;
    guayaba::NodeRef<guayaba::ListView> option_list;
    guayaba::NodeRef<guayaba::Label> capacity;
    guayaba::NodeRef<guayaba::Label> warning;
    guayaba::NodeRef<guayaba::Button> inspect;
    guayaba::NodeRef<guayaba::Button> prepare;
};

// Contenido ya calculado por MediaApp. La escena solo pinta; no conoce la
// matriz de compatibilidad ni consulta al controlador.
struct MediaSelectionView {
    std::vector<std::string> devices;
    int selected_device = -1;
    std::vector<std::string> sources;
    int selected_source = -1;
    std::string source_directory;
    std::vector<std::string> options;
    int selected_option = 0;
    std::vector<bool> option_enabled;
    std::string image_path;
    std::string label;
    std::string capacity;
    std::string warning;
    std::string warning_color = "BRIGHT_YELLOW";
    std::string prepare_text = "[ Preparar ]";
    bool prepare_disabled = true;
    bool inspect_disabled = false;
};

void bind_media_selection_scene(
    guayaba::NodeRef<guayaba::PanelContainer> root,
    MediaSelectionSceneWidgets& widgets, MediaApp& app);

void refresh_media_selection_scene(MediaSelectionSceneWidgets& widgets,
                                   const MediaSelectionView& view);

} // namespace booteable::ui

#endif // BOOTEABLE_UI_MEDIASELECTIONSCENE_HPP
