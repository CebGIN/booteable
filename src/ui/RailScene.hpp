#ifndef BOOTEABLE_UI_RAILSCENE_HPP
#define BOOTEABLE_UI_RAILSCENE_HPP

#include <string>

#include <guayaba/Guayaba.hpp>

namespace booteable::ui {

// Acciones que el rail puede disparar. Tanto el wizard histórico (AppScene)
// como el flujo unificado (MediaApp) lo hospedan; el rail no conoce a ninguno.
class IRailHost {
public:
    virtual ~IRailHost() = default;
    virtual void toggle_rail() = 0;
    virtual void open_export_page() = 0;
    virtual void close_export_page() = 0;
    virtual void request_refresh() = 0;
    virtual void quit() = 0;
    virtual void rail_back() = 0;
    virtual void cancel_preparation() = 0;
    virtual void request_export_standard() = 0;
    virtual void request_export_selected() = 0;
};

struct RailSceneWidgets {
    guayaba::NodeRef<guayaba::PanelContainer> panel;
    guayaba::NodeRef<guayaba::Button> toggle;
    guayaba::NodeRef<guayaba::Label> title;
    guayaba::NodeRef<guayaba::Button> export_button;
    guayaba::NodeRef<guayaba::Button> refresh;
    guayaba::NodeRef<guayaba::Button> exit;
    guayaba::NodeRef<guayaba::Button> back;
    guayaba::NodeRef<guayaba::Button> cancel;
    guayaba::NodeRef<guayaba::Button> export_64;
    guayaba::NodeRef<guayaba::Button> export_selected;
    guayaba::NodeRef<guayaba::Button> export_back;
};

// Qué acciones ofrece el rail en la pantalla actual. Las herramientas solo
// existen en el paso 1; durante la preparación queda Cancelar.
enum class RailMode {
    MainTools,
    ExportPage,
    Confirm,
    Progress,
    Result,
};

struct RailSceneState {
    RailMode mode = RailMode::MainTools;
    bool expanded = false;
    bool has_device = false;
    bool preparation_running = false;
    // La exportación solo está disponible en el flujo unificado cuando la
    // fuente es la imagen integrada.
    bool export_available = true;
    std::string device_path;
};

void bind_rail_scene(guayaba::NodeRef<guayaba::PanelContainer> root,
                     RailSceneWidgets& widgets, IRailHost& host);

void refresh_rail_scene(RailSceneWidgets& widgets, const RailSceneState& state);

} // namespace booteable::ui

#endif // BOOTEABLE_UI_RAILSCENE_HPP
