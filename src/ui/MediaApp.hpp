#ifndef BOOTEABLE_UI_MEDIAAPP_HPP
#define BOOTEABLE_UI_MEDIAAPP_HPP

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <guayaba/Guayaba.hpp>

#include "app/IPrepController.hpp"
#include "domain/Types.hpp"
#include "ui/MediaConfirmScene.hpp"
#include "ui/MediaProgressScene.hpp"
#include "ui/MediaSelectionScene.hpp"
#include "ui/RailScene.hpp"
#include "ui/UiFormat.hpp"

namespace booteable::ui {

enum class MediaScreen {
    Selection,
    Confirm,
    Progress,
};

// Procedencia de la imagen que se va a escribir. `Builtin` es la imagen
// integrada de la parte 1; `File` es una ISO o una imagen elegida en el
// navegador. Las dos recorren las mismas pantallas.
enum class MediaSourceKind {
    Builtin,
    File,
};

// Estado observable de la UI unificada. Las escenas solo pintan este estado;
// toda decisión (qué opción está disponible, cuánto espacio hace falta, si el
// plan es válido) pasa por IPrepController y el dominio.
struct MediaUiState {
    MediaScreen screen = MediaScreen::Selection;
    std::size_t device_index = 0;
    bool can_write = true;
    std::string write_reason;
    SafetyReport safety;

    MediaSourceKind source = MediaSourceKind::Builtin;
    std::string source_directory;
    std::vector<DirectoryEntry> source_entries;
    int source_index = 0;

    std::string image_path;
    ImageInfo image;
    bool image_inspected = false;
    std::string image_error;

    PrepMode mode = PrepMode::Builtin;
    PartitionScheme scheme = PartitionScheme::Gpt;
    FirmwareTarget target = FirmwareTarget::Uefi;
    FileSystemKind filesystem = FileSystemKind::Fat32;
    FormatOptions format;

    CapabilityReport capabilities;
    CapacityEstimate capacity;
    ValidationReport validation;

    bool confirmed = false;
    PrepProgress progress;
    PrepResult result;
    bool result_ready = false;
    std::size_t option_index = 0;

    bool rail_expanded = false;
    bool export_page = false;

    std::string status;
    StatusLevel status_level = StatusLevel::Hint;
};

/*
    Coordinador único del preparador: destino, fuente, opciones, confirmación y
    progreso. La fuente integrada es una entrada más del navegador; las demás
    son ISOs o imágenes del sistema de archivos. La escena declarativa vive en
    assets/ui/ y este objeto compone los roots, traduce la entrada y refresca
    los widgets. No enumera /sys, no abre /dev y no replica la matriz.
*/
class MediaApp : public IRailHost {
public:
    explicit MediaApp(IPrepController& controller);

    MediaApp(const MediaApp&) = delete;
    MediaApp& operator=(const MediaApp&) = delete;

    std::unique_ptr<guayaba::Node> build();

    void handle_key(guayaba::Key key);
    void tick();
    void refresh();

    // Acciones de la pantalla de selección.
    void select_device(int index);
    void select_source(int index);
    void activate_source();
    void navigate_to(std::string directory);
    void navigate_up();
    void reload_sources();
    void submit_path(std::string path);
    void set_image_path(std::string path);
    void inspect_image();
    void set_volume_label(std::string label);
    void select_option(int index);
    void change_option(int direction);
    void focus_source_list();
    void focus_image_field();
    void focus_options();
    void request_prepare();

    // Acciones de la pantalla de confirmación.
    void set_confirmed(bool confirmed);
    void accept_confirmation();
    void dismiss_confirmation();

    // Acciones de la pantalla de progreso/resultado.
    void advance();
    void cancel_preparation();
    void leave_result();
    void quit();

    // IRailHost: herramientas del rail compartido con el wizard histórico.
    void toggle_rail() override;
    void open_export_page() override;
    void close_export_page() override;
    void request_refresh() override;
    void rail_back() override;
    void request_export_standard() override;
    void request_export_selected() override;

    const MediaUiState& state() const { return state_; }
    IPrepController& controller() { return controller_; }
    bool result_ready() const { return result_ready_; }

    // Accesos de solo lectura para las pruebas headless.
    guayaba::NodeRef<guayaba::ListView> device_list() const;
    guayaba::NodeRef<guayaba::ListView> source_list() const;
    guayaba::NodeRef<guayaba::LineEdit> image_edit() const;
    guayaba::NodeRef<guayaba::LineEdit> label_edit() const;
    guayaba::NodeRef<guayaba::ListView> option_list() const;
    guayaba::NodeRef<guayaba::Button> inspect_button() const;
    guayaba::NodeRef<guayaba::Button> prepare_button() const;
    guayaba::NodeRef<guayaba::PanelContainer> selection_panel() const;
    guayaba::NodeRef<guayaba::SplitContainer> split() const;
    guayaba::NodeRef<guayaba::Label> selection_capacity() const;
    guayaba::NodeRef<guayaba::Label> selection_warning() const;
    guayaba::NodeRef<guayaba::Label> status_label() const;

    guayaba::NodeRef<guayaba::PanelContainer> rail() const;
    guayaba::NodeRef<guayaba::Control> rail_slot() const;
    guayaba::NodeRef<guayaba::Button> export_button() const;
    guayaba::NodeRef<guayaba::Button> export_standard_button() const;
    guayaba::NodeRef<guayaba::Button> export_selected_button() const;

    guayaba::NodeRef<guayaba::PanelContainer> confirm_panel() const;
    guayaba::NodeRef<guayaba::Label> confirm_device() const;
    guayaba::NodeRef<guayaba::Label> confirm_image() const;
    guayaba::NodeRef<guayaba::Label> confirm_config() const;
    guayaba::NodeRef<guayaba::Label> confirm_format() const;
    guayaba::NodeRef<guayaba::Label> confirm_capacity() const;
    guayaba::NodeRef<guayaba::Label> confirm_status() const;
    guayaba::NodeRef<guayaba::CheckBox> confirm_checkbox() const;
    guayaba::NodeRef<guayaba::Button> confirm_button() const;

    guayaba::NodeRef<guayaba::PanelContainer> progress_panel() const;
    guayaba::NodeRef<guayaba::Label> progress_title() const;
    guayaba::NodeRef<guayaba::Label> progress_status() const;
    guayaba::NodeRef<guayaba::Label> progress_result() const;
    guayaba::NodeRef<guayaba::ProgressBar> progress_bar() const;
    guayaba::NodeRef<guayaba::Button> continue_button() const;
    guayaba::NodeRef<guayaba::Button> cancel_button() const;

private:
    struct OptionRow {
        std::string text;
        bool enabled = false;
    };

    void show(MediaScreen screen);
    void sync_visibility();
    void refresh_screen();
    void refresh_selection();
    void refresh_confirm();
    void refresh_progress();
    void refresh_rail();
    void refresh_status();
    void focus_current_screen();
    void sync_list_windows();

    void recompute();
    void choose_default_device();
    void normalize_options();
    void choose_mode_for_image();
    void select_builtin();
    void select_file(const std::string& path);
    bool builtin_selected() const;
    MediaConfig config_for(const DeviceInfo& device, bool confirmed) const;
    MediaConfig current_config() const;
    PrepConfig legacy_config_for(const DeviceInfo& device,
                                 bool confirmed) const;
    const DeviceInfo* selected_device() const;
    const DeviceInfo* pending_device() const;
    RailMode rail_mode() const;

    std::vector<OptionRow> option_rows() const;
    std::string option_reason(const std::string& field) const;
    std::string warning_text() const;
    std::string warning_color() const;
    std::string hint_text() const;
    MediaSelectionView selection_view() const;
    MediaConfirmView confirm_view() const;
    MediaProgressView progress_view() const;
    void set_status(std::string text, StatusLevel level);
    bool ensure_image_inspected();
    bool prepare_enabled() const;

    IPrepController& controller_;
    MediaUiState state_;
    std::vector<DeviceInfo> devices_;
    std::optional<MediaConfig> pending_config_;
    std::string pending_device_path_;
    std::string confirm_status_;
    bool result_ready_ = false;
    bool built_ = false;

    std::unique_ptr<guayaba::Theme> theme_;

    RailSceneWidgets rail_;
    MediaSelectionSceneWidgets selection_;
    MediaConfirmSceneWidgets confirm_;
    MediaProgressSceneWidgets progress_;

    guayaba::NodeRef<guayaba::Label> status_;
    guayaba::NodeRef<guayaba::Control> rail_slot_;
    guayaba::NodeRef<guayaba::Control> stage_slot_;
    guayaba::NodeRef<guayaba::PanelContainer> selection_root_;
    guayaba::NodeRef<guayaba::PanelContainer> confirm_root_;
    guayaba::NodeRef<guayaba::PanelContainer> progress_root_;
};

} // namespace booteable::ui

#endif // BOOTEABLE_UI_MEDIAAPP_HPP
