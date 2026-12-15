#include "ui/MediaApp.hpp"

#include <algorithm>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "ui/UiAssets.hpp"

namespace booteable::ui {
namespace {

using guayaba::AnchorPreset;
using guayaba::Button;
using guayaba::Control;
using guayaba::InputEvent;
using guayaba::Key;
using guayaba::Label;
using guayaba::Node;
using guayaba::NodeRef;
using guayaba::PanelContainer;
using guayaba::Rect;
using guayaba::Script;
using guayaba::SplitContainer;
using guayaba::SplitOrientation;
using guayaba::Vec2;

// Ancho del rail plegado y desplegado. Coincide con el wizard histórico para
// que ambas UIs compartan la misma escena `rail`.
constexpr int kRailCollapsed = 5;
constexpr int kRailExpanded = 18;

constexpr std::size_t kModeRow = 0;
constexpr std::size_t kSchemeRow = 1;
constexpr std::size_t kTargetRow = 2;
constexpr std::size_t kFilesystemRow = 3;
constexpr std::size_t kClusterRow = 4;
constexpr std::size_t kFormatRow = 5;
constexpr std::size_t kOptionCount = 6;

template <typename T>
bool contains(const std::vector<T>& values, T value) {
    return std::find(values.begin(), values.end(), value) != values.end();
}

// Pantalla de la UI simple. El split pasa a dos columnas en terminales anchas y
// a dos filas en 80x24. El rail no existe en esta UI, así que el ancho
// disponible es el del escenario completo.
class MediaAdaptiveScreen : public Control {
public:
    explicit MediaAdaptiveScreen(const std::string& node_name)
        : Control(node_name) {}

    void set_split(NodeRef<SplitContainer> split) { split_ = split; }
    void set_rail_slot(NodeRef<Control> rail_slot) { rail_slot_ = rail_slot; }

    // En terminales de 24 filas se ocultan el kicker y la capacidad para que
    // el navegador y las opciones conserven filas útiles. El estado sigue
    // disponible en la confirmación y en la línea de estado.
    void set_compact_nodes(NodeRef<Label> kicker, NodeRef<Label> capacity) {
        kicker_ = kicker;
        capacity_ = capacity;
    }

    void on_update_layout(const Rect& parent_rect) override {
        int rail_width = 0;
        if (const Control* slot = rail_slot_.get()) {
            rail_width = slot->get_custom_minimum_size().x;
        }
        const int available = parent_rect.size.x - rail_width;
        const bool compact = parent_rect.size.y < 26;
        if (!initialized_ || compact != compact_) {
            compact_ = compact;
            if (auto* kicker = kicker_.get()) {
                kicker->set_visible(!compact);
            }
            if (auto* capacity = capacity_.get()) {
                capacity->set_visible(!compact);
            }
        }
        if (auto* split = split_.get()) {
            const bool wide = available >= 100;
            if (!initialized_ || wide != wide_) {
                initialized_ = true;
                wide_ = wide;
                split->set_orientation(wide ? SplitOrientation::VerticalDivider
                                            : SplitOrientation::HorizontalDivider);
                // En 80x24 el panel de destino comparte altura con el
                // navegador y las opciones; se le da lo justo para una USB.
                split->set_split_ratio(wide ? 0.38f : 0.20f);
            }
            split->set_min_first(wide ? 28 : 3);
            split->set_min_second(wide ? 38 : 10);
            split->set_custom_minimum_size(wide ? Vec2{40, 12} : Vec2{40, 12});
        }
        Control::on_update_layout(parent_rect);
    }

private:
    NodeRef<SplitContainer> split_;
    NodeRef<Control> rail_slot_;
    NodeRef<Label> kicker_;
    NodeRef<Label> capacity_;
    bool initialized_ = false;
    bool wide_ = false;
    bool compact_ = false;
};

class MediaScript : public Script<Node> {
public:
    explicit MediaScript(MediaApp* app) : app_(app) {}

    void on_enter_tree() override {
        if (app_ != nullptr) {
            app_->tick();
        }
    }

    void on_process(double delta_time) override {
        if (app_ == nullptr) {
            return;
        }
        elapsed_ += delta_time;
        if (elapsed_ < 0.1) {
            return;
        }
        elapsed_ -= 0.1;
        app_->tick();
    }

    void on_unhandled_input(const InputEvent& event) override {
        if (app_ == nullptr || !event.is_key() || !event.pressed) {
            return;
        }
        app_->handle_key(event.key);
    }

private:
    MediaApp* app_;
    double elapsed_ = 0.0;
};

std::string first_line(const std::vector<std::string>& lines) {
    return lines.empty() ? std::string() : lines.front();
}

} // namespace

MediaApp::MediaApp(IPrepController& controller) : controller_(controller) {}

std::unique_ptr<Node> MediaApp::build() {
    auto root = std::make_unique<Node>("root");

    NodeRef<MediaAdaptiveScreen> screen =
        root->add_child<MediaAdaptiveScreen>("screen");
    screen->set_anchor_preset(AnchorPreset::FullRect);
    screen->set_clip_children(true);

    UiAssetBundle bundle = build_ui_assets();
    theme_ = std::move(bundle.theme);
    screen->add_child(take_root(bundle, "shell"));

    NodeRef<Control> content = screen->get_node<Control>("content");
    rail_slot_ = content->get_node<Control>("app_frame/rail_slot");
    stage_slot_ = content->get_node<Control>("app_frame/shell/stage_slot");
    status_ = content->get_node<Label>("app_frame/shell/status");

    rail_slot_->add_child(take_root(bundle, "rail"));
    stage_slot_->add_child(take_root(bundle, "media_select"));
    stage_slot_->add_child(take_root(bundle, "media_confirm"));
    stage_slot_->add_child(take_root(bundle, "media_progress"));

    NodeRef<PanelContainer> rail_root =
        rail_slot_->get_node<PanelContainer>("rail");
    selection_root_ = stage_slot_->get_node<PanelContainer>("selection");
    confirm_root_ =
        stage_slot_->get_node<PanelContainer>("media_confirm");
    progress_root_ =
        stage_slot_->get_node<PanelContainer>("media_progress");

    bind_rail_scene(rail_root, rail_, *this);
    bind_media_selection_scene(selection_root_, selection_, *this);
    bind_media_confirm_scene(confirm_root_, confirm_, *this);
    bind_media_progress_scene(progress_root_, progress_, *this);

    screen->set_split(selection_.split);
    screen->set_rail_slot(rail_slot_);
    screen->set_compact_nodes(
        selection_root_->get_node<Label>("selection_layout/selection_kicker"),
        selection_root_->get_node<Label>(
            "selection_layout/selection_split/selection_options/"
            "selection_options_layout/selection_capacity"));

    root->attach_script<MediaScript>(this);

    built_ = true;
    state_.screen = MediaScreen::Selection;
    state_.source_directory = controller_.default_image_directory();
    reload_sources();
    sync_visibility();
    refresh();
    refresh_rail();
    focus_current_screen();
    refresh_status();
    return root;
}

void MediaApp::handle_key(Key key) {
    switch (key) {
    case Key::F10:
        if (state_.screen == MediaScreen::Progress &&
            controller_.running()) {
            set_status("Hay una preparación en curso; cancelá con Esc.",
                       StatusLevel::Warning);
            refresh_status();
            return;
        }
        quit();
        return;

    case Key::ESCAPE:
        if (state_.export_page) {
            close_export_page();
        } else if (state_.screen == MediaScreen::Confirm) {
            dismiss_confirmation();
        } else if (state_.screen == MediaScreen::Progress) {
            if (controller_.running()) {
                cancel_preparation();
            } else if (result_ready_) {
                leave_result();
            }
        } else if (state_.rail_expanded) {
            toggle_rail();
        } else {
            quit();
        }
        return;

    case Key::ENTER:
        if (state_.screen == MediaScreen::Selection) {
            if (source_list() && source_list()->is_focused()) {
                activate_source();
            } else if (image_edit() && image_edit()->is_focused()) {
                submit_path(image_edit()->get_text());
            } else if (option_list() && option_list()->is_focused()) {
                change_option(1);
            } else if (label_edit() && label_edit()->is_focused()) {
                focus_options();
            } else if (prepare_button() && prepare_button()->is_focused()) {
                request_prepare();
            }
        } else if (state_.screen == MediaScreen::Confirm) {
            accept_confirmation();
        } else if (state_.screen == MediaScreen::Progress) {
            advance();
        }
        return;

    case Key::TAB:
        if (state_.screen == MediaScreen::Selection) {
            if (source_list() && source_list()->is_focused() && image_edit()) {
                image_edit()->grab_focus();
            } else if (image_edit() && image_edit()->is_focused() &&
                       label_edit()) {
                label_edit()->grab_focus();
            } else if (label_edit() && label_edit()->is_focused() &&
                       option_list()) {
                option_list()->grab_focus();
            } else if (option_list() && option_list()->is_focused() &&
                       device_list()) {
                device_list()->grab_focus();
            } else if (device_list() && device_list()->is_focused() &&
                       inspect_button()) {
                inspect_button()->grab_focus();
            } else if (inspect_button() && inspect_button()->is_focused() &&
                       prepare_button()) {
                prepare_button()->grab_focus();
            } else if (source_list()) {
                source_list()->grab_focus();
            }
        } else if (state_.screen == MediaScreen::Confirm) {
            if (confirm_.checkbox) {
                confirm_.checkbox->grab_focus();
            }
        } else if (progress_.continue_button) {
            progress_.continue_button->grab_focus();
        }
        return;

    case Key::UP:
        if (state_.screen == MediaScreen::Selection && source_list() &&
            source_list()->is_focused()) {
            source_list()->move_selection(-1);
        } else if (state_.screen == MediaScreen::Selection && option_list() &&
                   option_list()->is_focused()) {
            option_list()->move_selection(-1);
        } else if (state_.screen == MediaScreen::Selection &&
                   device_list() && device_list()->is_focused()) {
            device_list()->move_selection(-1);
        }
        return;

    case Key::DOWN:
        if (state_.screen == MediaScreen::Selection && source_list() &&
            source_list()->is_focused()) {
            source_list()->move_selection(1);
        } else if (state_.screen == MediaScreen::Selection && option_list() &&
                   option_list()->is_focused()) {
            option_list()->move_selection(1);
        } else if (state_.screen == MediaScreen::Selection &&
                   device_list() && device_list()->is_focused()) {
            device_list()->move_selection(1);
        }
        return;

    case Key::BACKSPACE:
        if (state_.screen == MediaScreen::Selection && source_list() &&
            source_list()->is_focused()) {
            navigate_up();
        }
        return;

    case Key::LEFT:
        if (state_.screen == MediaScreen::Selection && option_list() &&
            option_list()->is_focused()) {
            change_option(-1);
        }
        return;

    case Key::RIGHT:
        if (state_.screen == MediaScreen::Selection && option_list() &&
            option_list()->is_focused()) {
            change_option(1);
        }
        return;

    case Key::F5:
        if (state_.screen == MediaScreen::Selection) {
            request_refresh();
        }
        return;

    case Key::F8:
        if (state_.screen == MediaScreen::Selection) {
            open_export_page();
        }
        return;

    case Key::F9:
        toggle_rail();
        return;

    case Key::SPACE:
        if (state_.screen == MediaScreen::Confirm) {
            set_confirmed(!state_.confirmed);
        }
        return;

    default:
        return;
    }
}

void MediaApp::tick() {
    if (!built_) {
        return;
    }
    // El layout puede correr después del refresco que fija la selección. En el
    // primer frame se corrige la ventana para que la fila elegida sea visible.
    sync_list_windows();
    if (state_.screen != MediaScreen::Progress) {
        return;
    }

    if (controller_.running()) {
        state_.progress = controller_.progress();
        refresh_progress();
        return;
    }

    if (result_ready_) {
        return;
    }

    state_.result = controller_.result();
    state_.progress = controller_.progress();
    if (state_.result.outcome == PrepOutcome::None) {
        state_.result.outcome = PrepOutcome::Cancelled;
        state_.result.message =
            "La preparación terminó sin un resultado explícito.";
    }
    result_ready_ = true;
    refresh_progress();
    refresh_status();
}

void MediaApp::refresh() {
    devices_ = controller_.devices();
    state_.can_write = controller_.can_write();
    state_.write_reason = controller_.write_block_reason();

    if (devices_.empty()) {
        state_.device_index = 0;
        state_.safety = SafetyReport{};
        state_.safety.verdict = SafetyVerdict::Rejected;
        state_.safety.reasons.push_back("No se detectaron dispositivos USB.");
    } else {
        if (state_.device_index >= devices_.size()) {
            state_.device_index = devices_.size() - 1;
        }
        // Arrancar en el primer destino permitido evita que un disco interno
        // (siempre primero en sysfs) deje la preparación deshabilitada.
        choose_default_device();
    }

    recompute();
    if (built_) {
        refresh_selection();
        refresh_rail();
        refresh_status();
    }
}

void MediaApp::choose_default_device() {
    if (devices_.empty()) {
        state_.device_index = 0;
        state_.safety = SafetyReport{};
        state_.safety.verdict = SafetyVerdict::Rejected;
        state_.safety.reasons.push_back("No se detectaron dispositivos USB.");
        return;
    }

    // Si la selección actual ya es válida, se conserva (por ejemplo tras F5).
    if (state_.device_index < devices_.size()) {
        const SafetyReport current =
            controller_.safety(devices_[state_.device_index]);
        if (current.verdict != SafetyVerdict::Rejected) {
            state_.safety = current;
            return;
        }
    }

    for (std::size_t index = 0; index < devices_.size(); ++index) {
        const SafetyReport report = controller_.safety(devices_[index]);
        if (report.verdict != SafetyVerdict::Rejected) {
            state_.device_index = index;
            state_.safety = report;
            return;
        }
    }

    state_.device_index = 0;
    state_.safety = controller_.safety(devices_.front());
}

void MediaApp::select_device(int index) {
    if (state_.screen != MediaScreen::Selection || devices_.empty()) {
        return;
    }
    const int last = static_cast<int>(devices_.size()) - 1;
    state_.device_index =
        static_cast<std::size_t>(std::max(0, std::min(index, last)));
    state_.safety = controller_.safety(devices_[state_.device_index]);
    state_.status.clear();
    state_.status_level = StatusLevel::Hint;
    recompute();
    refresh_selection();
    refresh_rail();
    refresh_status();
}

void MediaApp::select_source(int index) {
    if (index < 0) {
        return;
    }
    state_.source_index = index;
}

void MediaApp::activate_source() {
    if (state_.screen != MediaScreen::Selection) {
        return;
    }
    const int index = state_.source_index;
    if (index == 0) {
        select_builtin();
        return;
    }
    if (index == 1) {
        navigate_up();
        return;
    }
    const int entry_index = index - 2;
    if (entry_index < 0 ||
        static_cast<std::size_t>(entry_index) >= state_.source_entries.size()) {
        return;
    }
    const DirectoryEntry& entry =
        state_.source_entries[static_cast<std::size_t>(entry_index)];
    if (entry.is_directory) {
        navigate_to(entry.path);
    } else {
        select_file(entry.path);
    }
}

void MediaApp::navigate_to(std::string directory) {
    if (directory.empty()) {
        return;
    }
    state_.source_directory = std::move(directory);
    state_.source_index = 1;   // ".." queda resaltado al entrar
    reload_sources();
    refresh_selection();
    refresh_status();
}

void MediaApp::navigate_up() {
    const std::string parent =
        controller_.parent_directory(state_.source_directory);
    if (parent.empty() || parent == state_.source_directory) {
        return;
    }
    navigate_to(parent);
}

void MediaApp::reload_sources() {
    std::string error;
    state_.source_entries =
        controller_.browse_images(state_.source_directory, error);
    if (!error.empty()) {
        state_.source_entries.clear();
        if (built_) {
            set_status(error, StatusLevel::Error);
        }
    }
    const int last = static_cast<int>(state_.source_entries.size()) + 1;
    if (state_.source_index > last) {
        state_.source_index = last;
    }
    if (state_.source_index < 0) {
        state_.source_index = 0;
    }
}

void MediaApp::submit_path(std::string path) {
    if (path.empty()) {
        set_status("Escribí una ruta o elegí una fuente de la lista.",
                   StatusLevel::Error);
        refresh_selection();
        refresh_status();
        return;
    }
    if (controller_.is_directory(path)) {
        navigate_to(std::move(path));
        return;
    }
    select_file(path);
}

void MediaApp::select_builtin() {
    state_.source = MediaSourceKind::Builtin;
    state_.mode = PrepMode::Builtin;
    state_.image_path.clear();
    state_.image = ImageInfo{};
    state_.image_inspected = false;
    state_.image_error.clear();
    state_.source_index = 0;
    state_.status.clear();
    state_.status_level = StatusLevel::Hint;
    recompute();
    if (built_) {
        refresh_selection();
        refresh_status();
    }
}

void MediaApp::select_file(const std::string& path) {
    state_.source = MediaSourceKind::File;
    state_.image_path = path;
    state_.image = ImageInfo{};
    state_.image_inspected = false;
    state_.image_error.clear();
    state_.mode = PrepMode::Raw;
    state_.status.clear();
    state_.status_level = StatusLevel::Hint;
    recompute();
    inspect_image();
}

void MediaApp::set_image_path(std::string path) {
    if (path == state_.image_path) {
        return;
    }
    if (path.empty()) {
        state_.image_path.clear();
        state_.image = ImageInfo{};
        state_.image_inspected = false;
        state_.image_error.clear();
    } else {
        state_.source = MediaSourceKind::File;
        state_.image_path = std::move(path);
        state_.image = ImageInfo{};
        state_.image_inspected = false;
        state_.image_error.clear();
        if (state_.mode == PrepMode::Builtin) {
            state_.mode = PrepMode::Raw;
        }
    }
    state_.status.clear();
    state_.status_level = StatusLevel::Hint;
    recompute();
    if (built_) {
        refresh_selection();
        refresh_status();
    }
}

void MediaApp::inspect_image() {
    if (state_.source == MediaSourceKind::Builtin) {
        return;
    }
    const std::string path = state_.image_path;
    if (path.empty()) {
        set_status("Escribí la ruta de una imagen antes de inspeccionar.",
                   StatusLevel::Error);
        refresh_selection();
        refresh_status();
        return;
    }

    std::string error;
    ImageInfo info = controller_.inspect_image(path, error);
    if (!error.empty()) {
        state_.image = ImageInfo{};
        state_.image_inspected = false;
        state_.image_error = error;
        set_status(error, StatusLevel::Error);
        recompute();
        refresh_selection();
        refresh_status();
        return;
    }

    if (info.path.empty()) {
        info.path = path;
    }
    state_.image = std::move(info);
    state_.image_inspected = true;
    state_.image_error.clear();
    choose_mode_for_image();
    recompute();

    std::string message = "Imagen inspeccionada: " +
                          image_kind_label(state_.image.kind) + " · " +
                          format_bytes(state_.image.size_bytes) + " · " +
                          boot_label(state_.image.boot);
    if (!state_.image.warnings.empty()) {
        set_status(message + " · " + first_line(state_.image.warnings),
                   StatusLevel::Warning);
    } else {
        set_status(message, StatusLevel::Success);
    }
    refresh_selection();
    refresh_status();
}

void MediaApp::set_volume_label(std::string label) {
    if (state_.format.volume_label == label) {
        return;
    }
    state_.format.volume_label = std::move(label);
    state_.status.clear();
    state_.status_level = StatusLevel::Hint;
    recompute();
    if (built_) {
        refresh_selection();
        refresh_status();
    }
}

void MediaApp::select_option(int index) {
    if (index < 0) {
        return;
    }
    state_.option_index =
        std::min(static_cast<std::size_t>(index), kOptionCount - 1);
}

void MediaApp::change_option(int direction) {
    if (state_.screen != MediaScreen::Selection || direction == 0) {
        return;
    }
    if (builtin_selected()) {
        return;
    }

    const std::size_t row = state_.option_index;
    if (row == kModeRow) {
        if (state_.capabilities.iso_extract) {
            state_.mode = state_.mode == PrepMode::Raw ? PrepMode::IsoExtract
                                                       : PrepMode::Raw;
        } else {
            state_.mode = PrepMode::Raw;
        }
    } else if (row == kSchemeRow) {
        if (state_.mode != PrepMode::Raw &&
            !state_.capabilities.schemes.empty()) {
            const std::vector<PartitionScheme>& values =
                state_.capabilities.schemes;
            auto found = std::find(values.begin(), values.end(), state_.scheme);
            if (found == values.end()) {
                state_.scheme = values.front();
            } else if (direction > 0) {
                state_.scheme = *(std::next(found) == values.end()
                                      ? values.begin()
                                      : std::next(found));
            } else {
                state_.scheme = (found == values.begin() ? values.back()
                                                         : *std::prev(found));
            }
        }
    } else if (row == kTargetRow) {
        if (state_.mode != PrepMode::Raw &&
            !state_.capabilities.targets.empty()) {
            const std::vector<FirmwareTarget>& values =
                state_.capabilities.targets;
            auto found = std::find(values.begin(), values.end(), state_.target);
            if (found == values.end()) {
                state_.target = values.front();
            } else if (direction > 0) {
                state_.target = *(std::next(found) == values.end()
                                      ? values.begin()
                                      : std::next(found));
            } else {
                state_.target = (found == values.begin() ? values.back()
                                                         : *std::prev(found));
            }
        }
    } else if (row == kFilesystemRow) {
        if (state_.mode != PrepMode::Raw &&
            !state_.capabilities.filesystems.empty()) {
            const std::vector<FileSystemKind>& values =
                state_.capabilities.filesystems;
            auto found =
                std::find(values.begin(), values.end(), state_.filesystem);
            if (found == values.end()) {
                state_.filesystem = values.front();
            } else if (direction > 0) {
                state_.filesystem = *(std::next(found) == values.end()
                                          ? values.begin()
                                          : std::next(found));
            } else {
                state_.filesystem = (found == values.begin() ? values.back()
                                                             : *std::prev(found));
            }
        }
    } else if (row == kClusterRow) {
        if (state_.mode != PrepMode::Raw) {
            static const std::uint32_t kSizes[] = {
                0, 512, 1024, 2048, 4096, 8192, 16384, 32768, 65536};
            constexpr int kSizeCount = 9;
            int current = 0;
            for (int index = 0; index < kSizeCount; ++index) {
                if (kSizes[index] == state_.format.cluster_bytes) {
                    current = index;
                    break;
                }
            }
            current = (current + (direction > 0 ? 1 : -1) + kSizeCount) %
                      kSizeCount;
            state_.format.cluster_bytes = kSizes[current];
        }
    } else if (row == kFormatRow) {
        if (state_.mode != PrepMode::Raw) {
            state_.format.quick = !state_.format.quick;
        }
    }

    state_.status.clear();
    state_.status_level = StatusLevel::Hint;
    recompute();
    refresh_selection();
    refresh_status();
}

void MediaApp::focus_source_list() {
    if (source_list()) {
        source_list()->grab_focus();
    }
}

void MediaApp::focus_image_field() {
    if (image_edit()) {
        image_edit()->grab_focus();
    }
}

void MediaApp::focus_options() {
    if (option_list()) {
        option_list()->grab_focus();
    }
}

RailMode MediaApp::rail_mode() const {
    if (state_.export_page) {
        return RailMode::ExportPage;
    }
    switch (state_.screen) {
    case MediaScreen::Selection:
        return RailMode::MainTools;
    case MediaScreen::Confirm:
        return RailMode::Confirm;
    case MediaScreen::Progress:
        return result_ready_ ? RailMode::Result : RailMode::Progress;
    }
    return RailMode::MainTools;
}

void MediaApp::sync_list_windows() {
    const auto ensure_visible = [](guayaba::NodeRef<guayaba::ListView> list) {
        if (!list) {
            return;
        }
        const int selected = list->selected();
        const int visible = list->visible_count();
        if (selected < 0 || visible <= 0) {
            return;
        }
        const int scroll = list->scroll();
        if (selected < scroll) {
            list->set_scroll(selected);
        } else if (selected >= scroll + visible) {
            list->set_scroll(selected - visible + 1);
        }
    };
    ensure_visible(selection_.device_list);
    ensure_visible(selection_.source_list);
    ensure_visible(selection_.option_list);
}

void MediaApp::refresh_rail() {
    if (!rail_slot_) {
        return;
    }
    rail_slot_->set_custom_minimum_size(
        Vec2{state_.rail_expanded ? kRailExpanded : kRailCollapsed, 0});

    RailSceneState rail_state;
    rail_state.mode = rail_mode();
    rail_state.expanded = state_.rail_expanded;
    rail_state.preparation_running = controller_.running();
    rail_state.export_available = builtin_selected();
    if (const DeviceInfo* device = selected_device()) {
        rail_state.has_device = true;
        rail_state.device_path = device->path;
    }
    refresh_rail_scene(rail_, rail_state);
}

void MediaApp::toggle_rail() {
    state_.rail_expanded = !state_.rail_expanded;
    if (!state_.rail_expanded) {
        state_.export_page = false;
    }
    refresh_rail();
    refresh_status();
}

void MediaApp::open_export_page() {
    if (state_.screen != MediaScreen::Selection) {
        return;
    }
    if (!builtin_selected()) {
        set_status("La exportación solo aplica a la imagen integrada.",
                   StatusLevel::Warning);
        refresh_status();
        return;
    }
    state_.export_page = true;
    state_.rail_expanded = true;
    state_.status.clear();
    state_.status_level = StatusLevel::Hint;
    refresh_rail();
    refresh_status();
    if (rail_.export_64) {
        rail_.export_64->grab_focus();
    }
}

void MediaApp::close_export_page() {
    state_.export_page = false;
    refresh_rail();
    refresh_status();
    focus_source_list();
}

void MediaApp::rail_back() {
    if (state_.export_page) {
        close_export_page();
        return;
    }
    if (state_.screen == MediaScreen::Confirm) {
        dismiss_confirmation();
        return;
    }
    if (state_.screen == MediaScreen::Progress && result_ready_) {
        leave_result();
        return;
    }
    if (state_.screen == MediaScreen::Selection && state_.rail_expanded) {
        toggle_rail();
    }
}

void MediaApp::request_export_standard() {
    if (!builtin_selected()) {
        close_export_page();
        return;
    }
    const DeviceInfo* device = selected_device();
    PrepConfig config =
        legacy_config_for(device == nullptr ? DeviceInfo{} : *device, true);

    std::string image_path;
    std::string error;
    if (controller_.export_default_image(config, image_path, error,
                                         ExportGeometry::Standard)) {
        set_status("Imagen exportada: " + image_path + " (64 MiB, sector 512)",
                   StatusLevel::Success);
    } else {
        set_status("No se pudo exportar la imagen: " + error,
                   StatusLevel::Error);
    }
    state_.export_page = false;
    refresh_rail();
    refresh_status();
    focus_source_list();
}

void MediaApp::request_export_selected() {
    if (!builtin_selected()) {
        close_export_page();
        return;
    }
    const DeviceInfo* device = selected_device();
    if (device == nullptr) {
        set_status("Elegí una USB para exportar con su geometría.",
                   StatusLevel::Warning);
        refresh_status();
        return;
    }

    PrepConfig config = legacy_config_for(*device, true);
    std::string image_path;
    std::string error;
    if (controller_.export_default_image(config, image_path, error,
                                         ExportGeometry::Selected)) {
        set_status("Imagen exportada: " + image_path + " (" +
                       format_bytes(device->size_bytes) + ", sector " +
                       std::to_string(device->logical_sector) + " B)",
                   StatusLevel::Success);
    } else {
        set_status("No se pudo exportar la imagen: " + error,
                   StatusLevel::Error);
    }
    state_.export_page = false;
    refresh_rail();
    refresh_status();
    focus_source_list();
}

void MediaApp::request_refresh() {
    if (state_.screen != MediaScreen::Selection) {
        return;
    }
    std::string selected_path;
    if (const DeviceInfo* device = selected_device()) {
        selected_path = device->path;
    }

    devices_ = controller_.devices();
    if (!devices_.empty()) {
        const auto found = std::find_if(
            devices_.begin(), devices_.end(),
            [&selected_path](const DeviceInfo& device) {
                return device.path == selected_path;
            });
        if (found != devices_.end()) {
            state_.device_index =
                static_cast<std::size_t>(std::distance(devices_.begin(), found));
        } else if (state_.device_index >= devices_.size()) {
            state_.device_index = devices_.size() - 1;
        }
    }
    choose_default_device();

    state_.can_write = controller_.can_write();
    state_.write_reason = controller_.write_block_reason();
    reload_sources();
    recompute();
    refresh_selection();
    refresh_rail();
    set_status(devices_.empty() ? "No se detectaron dispositivos USB."
                                : "Lista de dispositivos actualizada.",
               devices_.empty() ? StatusLevel::Error : StatusLevel::Info);
    refresh_status();
}

bool MediaApp::ensure_image_inspected() {
    if (builtin_selected()) {
        return true;
    }
    if (state_.image_inspected && state_.image.path == state_.image_path) {
        return true;
    }
    inspect_image();
    return state_.image_inspected;
}

void MediaApp::request_prepare() {
    if (state_.screen != MediaScreen::Selection) {
        return;
    }
    if (!ensure_image_inspected()) {
        return;
    }

    const DeviceInfo* device = selected_device();
    if (device == nullptr) {
        set_status("No hay dispositivos USB para preparar.", StatusLevel::Error);
        refresh_selection();
        refresh_status();
        return;
    }
    if (!state_.can_write) {
        set_status(state_.write_reason.empty()
                       ? "Se requieren privilegios para escribir la USB."
                       : state_.write_reason,
                   StatusLevel::Warning);
        refresh_selection();
        refresh_status();
        return;
    }

    state_.safety = controller_.safety(*device);
    if (state_.safety.verdict == SafetyVerdict::Rejected) {
        set_status(state_.safety.reasons.empty()
                       ? "El destino fue rechazado por la política de seguridad."
                       : state_.safety.reasons.front(),
                   StatusLevel::Error);
        refresh_selection();
        refresh_status();
        return;
    }

    const MediaConfig config = config_for(*device, true);
    const ValidationReport report =
        controller_.validate_media(config, state_.image);
    if (!report.ok()) {
        state_.validation = report;
        set_status(report.issues.front().message, StatusLevel::Error);
        refresh_selection();
        refresh_status();
        return;
    }

    const CapacityEstimate capacity = controller_.estimate(config, state_.image);
    if (!capacity.ok) {
        state_.capacity = capacity;
        set_status(capacity.error.empty()
                       ? "No se pudo calcular la capacidad del destino."
                       : capacity.error,
                   StatusLevel::Error);
        refresh_selection();
        refresh_status();
        return;
    }

    pending_config_ = config;
    pending_device_path_ = device->path;
    state_.confirmed = false;
    confirm_status_.clear();
    state_.status.clear();
    state_.status_level = StatusLevel::Hint;
    show(MediaScreen::Confirm);
}

void MediaApp::set_confirmed(bool confirmed) {
    if (state_.screen != MediaScreen::Confirm) {
        return;
    }
    state_.confirmed = confirmed;
    if (confirmed) {
        confirm_status_.clear();
    }
    refresh_confirm();
}

void MediaApp::accept_confirmation() {
    if (state_.screen != MediaScreen::Confirm) {
        return;
    }
    if (!state_.confirmed) {
        confirm_status_ =
            "Marcá la casilla de advertencia antes de sobrescribir la USB.";
        refresh_confirm();
        return;
    }
    if (!pending_config_) {
        confirm_status_ = "No hay un plan de preparación pendiente.";
        refresh_confirm();
        return;
    }

    const DeviceInfo* found = pending_device();
    if (found == nullptr) {
        confirm_status_ = "El dispositivo desapareció.";
        refresh_confirm();
        return;
    }
    MediaConfig config = *pending_config_;
    config.device = *found;
    config.overwrite_confirmed = true;

    if (!state_.can_write) {
        confirm_status_ = state_.write_reason.empty()
                              ? "Se requieren privilegios para escribir la USB."
                              : state_.write_reason;
        refresh_confirm();
        return;
    }

    state_.safety = controller_.safety(config.device);
    if (state_.safety.verdict == SafetyVerdict::Rejected) {
        confirm_status_ = state_.safety.reasons.empty()
                              ? "El destino fue rechazado por la política de seguridad."
                              : state_.safety.reasons.front();
        refresh_confirm();
        return;
    }

    const ValidationReport report =
        controller_.validate_media(config, state_.image);
    if (!report.ok()) {
        confirm_status_ = report.issues.front().message;
        refresh_confirm();
        return;
    }

    state_.progress = PrepProgress{};
    state_.result = PrepResult{};
    result_ready_ = false;
    pending_config_ = config;

    if (!controller_.start_media(config)) {
        state_.progress = controller_.progress();
        state_.result = controller_.result();
        if (state_.result.outcome == PrepOutcome::None) {
            state_.result.outcome = PrepOutcome::InvalidTarget;
            state_.result.failed_stage = PrepStage::Validating;
            state_.result.message =
                "El controlador no pudo iniciar la preparación del medio.";
        }
        result_ready_ = true;
        show(MediaScreen::Progress);
        return;
    }

    state_.progress = controller_.progress();
    show(MediaScreen::Progress);
}

void MediaApp::dismiss_confirmation() {
    if (state_.screen != MediaScreen::Confirm) {
        return;
    }
    state_.confirmed = false;
    confirm_status_.clear();
    pending_config_.reset();
    pending_device_path_.clear();
    state_.status.clear();
    state_.status_level = StatusLevel::Hint;
    show(MediaScreen::Selection);
}

void MediaApp::advance() {
    if (state_.screen != MediaScreen::Progress) {
        return;
    }
    if (controller_.running()) {
        if (state_.progress.waiting) {
            controller_.continue_preparation();
            state_.progress = controller_.progress();
            refresh_progress();
            refresh_status();
        }
        return;
    }
    if (result_ready_) {
        leave_result();
    }
}

void MediaApp::cancel_preparation() {
    if (state_.screen != MediaScreen::Progress) {
        return;
    }
    if (!controller_.running()) {
        if (result_ready_) {
            refresh_progress();
        }
        return;
    }
    controller_.cancel();
    state_.progress = controller_.progress();
    tick();
    refresh_status();
}

void MediaApp::leave_result() {
    state_.result = PrepResult{};
    state_.progress = PrepProgress{};
    state_.confirmed = false;
    state_.status.clear();
    state_.status_level = StatusLevel::Hint;
    result_ready_ = false;
    pending_config_.reset();
    pending_device_path_.clear();
    show(MediaScreen::Selection);
    refresh();
    focus_current_screen();
}

void MediaApp::quit() {
    guayaba::SceneManager::get_instance().stop_running();
}

void MediaApp::show(MediaScreen screen) {
    state_.screen = screen;
    sync_visibility();
    refresh_screen();
    refresh_rail();
    focus_current_screen();
    refresh_status();
}

void MediaApp::sync_visibility() {
    if (!selection_root_) {
        return;
    }
    selection_root_->set_visible(state_.screen == MediaScreen::Selection);
    confirm_root_->set_visible(state_.screen == MediaScreen::Confirm);
    progress_root_->set_visible(state_.screen == MediaScreen::Progress);
}

void MediaApp::refresh_screen() {
    switch (state_.screen) {
    case MediaScreen::Selection:
        refresh_selection();
        break;
    case MediaScreen::Confirm:
        refresh_confirm();
        break;
    case MediaScreen::Progress:
        refresh_progress();
        break;
    }
}

void MediaApp::refresh_selection() {
    refresh_media_selection_scene(selection_, selection_view());
}

void MediaApp::refresh_confirm() {
    refresh_media_confirm_scene(confirm_, confirm_view());
}

void MediaApp::refresh_progress() {
    refresh_media_progress_scene(progress_, progress_view());
}

void MediaApp::refresh_status() {
    if (!status_) {
        return;
    }
    std::string text = state_.status;
    StatusLevel level = state_.status_level;
    if (text.empty()) {
        if (!state_.can_write && state_.screen == MediaScreen::Selection) {
            text = state_.write_reason.empty()
                       ? "Se requieren privilegios para escribir la USB."
                       : state_.write_reason;
            level = StatusLevel::Warning;
        } else {
            text = hint_text();
            level = StatusLevel::Hint;
        }
    }
    status_->set_text(text);
    status_->set_text_color(status_color(level));
}

void MediaApp::focus_current_screen() {
    switch (state_.screen) {
    case MediaScreen::Selection:
        if (state_.export_page) {
            if (rail_.export_64) {
                rail_.export_64->grab_focus();
            }
        } else if (source_list()) {
            source_list()->grab_focus();
        } else if (image_edit()) {
            image_edit()->grab_focus();
        }
        break;
    case MediaScreen::Confirm:
        if (confirm_.checkbox) {
            confirm_.checkbox->grab_focus();
        }
        break;
    case MediaScreen::Progress:
        if (progress_.continue_button) {
            progress_.continue_button->grab_focus();
        }
        break;
    }
}

void MediaApp::recompute() {
    const MediaConfig config = current_config();
    state_.capabilities = controller_.capabilities(state_.image, config);
    normalize_options();

    const MediaConfig normalized = current_config();
    state_.capacity = controller_.estimate(normalized, state_.image);
    state_.validation = controller_.validate_media(normalized, state_.image);
}

void MediaApp::choose_mode_for_image() {
    if (builtin_selected()) {
        state_.mode = PrepMode::Builtin;
        return;
    }
    const ImageKind kind = state_.image.kind;
    const bool iso = state_.image.has_iso9660 || kind == ImageKind::Iso9660 ||
                     kind == ImageKind::IsoHybrid;
    // La ISO se extrae; cualquier otra imagen se copia en bruto. La fila de
    // modo permite cambiar de estrategia cuando la ISO también admita copia.
    state_.mode = iso ? PrepMode::IsoExtract : PrepMode::Raw;
    if (iso) {
        state_.scheme = PartitionScheme::Gpt;
        state_.target = FirmwareTarget::Uefi;
        state_.filesystem = FileSystemKind::Fat32;
    }
}

bool MediaApp::builtin_selected() const {
    return state_.source == MediaSourceKind::Builtin;
}

void MediaApp::normalize_options() {
    if (builtin_selected()) {
        state_.mode = PrepMode::Builtin;
        return;
    }
    if (state_.mode == PrepMode::IsoExtract &&
        !state_.capabilities.iso_extract) {
        state_.mode = PrepMode::Raw;
    }
    if (state_.mode != PrepMode::IsoExtract) {
        return;
    }

    if (!state_.capabilities.targets.empty() &&
        !contains(state_.capabilities.targets, state_.target)) {
        state_.target = state_.capabilities.targets.front();
        state_.capabilities =
            controller_.capabilities(state_.image, current_config());
    }
    if (!state_.capabilities.schemes.empty() &&
        !contains(state_.capabilities.schemes, state_.scheme)) {
        state_.scheme = state_.capabilities.schemes.front();
    }
    if (!state_.capabilities.filesystems.empty() &&
        !contains(state_.capabilities.filesystems, state_.filesystem)) {
        state_.filesystem = state_.capabilities.filesystems.front();
    }
}

MediaConfig MediaApp::config_for(const DeviceInfo& device,
                                 bool confirmed) const {
    MediaConfig config;
    config.device = device;
    if (builtin_selected()) {
        // La imagen integrada no usa la ruta elegida: la geometría P1 y el EFI
        // incrustado la definen.
        config.mode = PrepMode::Builtin;
        config.image_path.clear();
        config.scheme = PartitionScheme::Gpt;
        config.target = FirmwareTarget::Uefi;
        config.fs = FileSystemKind::Fat32;
    } else {
        config.image_path = state_.image_path;
        config.mode = state_.mode;
        config.scheme = state_.scheme;
        config.target = state_.target;
        config.fs = state_.filesystem;
    }
    config.format = state_.format;
    config.overwrite_confirmed = confirmed;
    return config;
}

PrepConfig MediaApp::legacy_config_for(const DeviceInfo& device,
                                       bool confirmed) const {
    PrepConfig config;
    config.device = device;
    config.volume_label = state_.format.volume_label;
    config.overwrite_confirmed = confirmed;
    return config;
}

MediaConfig MediaApp::current_config() const {
    if (const DeviceInfo* device = selected_device()) {
        return config_for(*device, true);
    }
    DeviceInfo empty;
    empty.path = state_.image_path;
    return config_for(empty, true);
}

const DeviceInfo* MediaApp::selected_device() const {
    if (devices_.empty() || state_.device_index >= devices_.size()) {
        return nullptr;
    }
    return &devices_[state_.device_index];
}

const DeviceInfo* MediaApp::pending_device() const {
    if (pending_device_path_.empty()) {
        return nullptr;
    }
    const auto found = std::find_if(
        devices_.begin(), devices_.end(),
        [this](const DeviceInfo& device) {
            return device.path == pending_device_path_;
        });
    return found == devices_.end() ? nullptr : &*found;
}

std::string MediaApp::option_reason(const std::string& field) const {
    for (const ValidationIssue& issue : state_.capabilities.reasons) {
        if (issue.field == field) {
            return issue.message;
        }
    }
    return {};
}

std::vector<MediaApp::OptionRow> MediaApp::option_rows() const {
    std::vector<OptionRow> rows;
    rows.reserve(kOptionCount);

    if (builtin_selected()) {
        // Opciones fijas del modo integrado: se muestran para que el usuario
        // sepa qué va a escribir, pero no se pueden cambiar.
        rows.push_back(OptionRow{"Fuente: Imagen integrada BOOTEABLE", true});
        rows.push_back(
            OptionRow{"Esquema: GPT · lo define la imagen integrada", false});
        rows.push_back(
            OptionRow{"Arranque: UEFI · lo define la imagen integrada", false});
        rows.push_back(OptionRow{
            "Sistema de archivos: FAT32 · lo define la imagen integrada",
            false});
        rows.push_back(OptionRow{"Clúster: automático", false});
        rows.push_back(
            OptionRow{"Formato: lo define la imagen integrada", false});
        return rows;
    }

    std::string mode_text = "Modo: " + mode_label(state_.mode);
    const bool mode_enabled =
        state_.image_inspected &&
        (state_.image.has_iso9660 ||
         state_.image.kind == ImageKind::Iso9660 ||
         state_.image.kind == ImageKind::IsoHybrid);
    if (!mode_enabled) {
        std::string reason = option_reason("image.kind");
        if (reason.empty()) {
            reason = state_.image_inspected
                         ? "esta imagen se copia tal cual"
                         : "inspeccioná una imagen para elegir el modo";
        }
        mode_text += " · " + reason;
    } else if (state_.mode == PrepMode::IsoExtract) {
        mode_text += " (automático)";
    }
    rows.push_back(OptionRow{mode_text, mode_enabled});

    const bool raw = state_.mode == PrepMode::Raw;
    auto add_choice = [&rows, raw](const std::string& prefix,
                                   const std::string& value, bool available,
                                   const std::string& reason,
                                   const std::string& raw_reason) {
        if (raw) {
            rows.push_back(
                OptionRow{prefix + ": — (" + raw_reason + ")", false});
        } else if (!available) {
            rows.push_back(OptionRow{prefix + ": — (" + reason + ")", false});
        } else {
            rows.push_back(OptionRow{prefix + ": " + value, true});
        }
    };

    add_choice("Esquema", scheme_label(state_.scheme),
               !state_.capabilities.schemes.empty(),
               option_reason("scheme").empty()
                   ? "sin esquema compatible"
                   : option_reason("scheme"),
               "lo define la imagen");
    add_choice("Arranque", target_label(state_.target),
               !state_.capabilities.targets.empty(),
               option_reason("target").empty() ? "sin destino de arranque compatible"
                                               : option_reason("target"),
               "raw conserva el cargador de la imagen");
    add_choice("Sistema de archivos", filesystem_label(state_.filesystem),
               !state_.capabilities.filesystems.empty(),
               option_reason("filesystem").empty()
                   ? "el volumen no entra en el destino"
                   : option_reason("filesystem"),
               "raw no formatea");

    // Si la imagen solo admite uno de los dos destinos, el otro no se ofrece
    // pero su motivo queda visible en la misma fila.
    if (!raw && !state_.capabilities.targets.empty()) {
        const std::string reason = option_reason("target");
        const bool uefi = contains(state_.capabilities.targets,
                                   FirmwareTarget::Uefi);
        const bool bios = contains(state_.capabilities.targets,
                                   FirmwareTarget::Bios);
        if ((!uefi || !bios) && !reason.empty()) {
            rows[kTargetRow].text += " · no disponible: " + reason;
        }
    }
    // BIOS + GPT se rechaza aunque el esquema MBR sí esté disponible. El motivo
    // se muestra para que la combinación no parezca una omisión de la UI.
    if (!raw) {
        const std::string reason = option_reason("scheme");
        if (!reason.empty() && !state_.capabilities.schemes.empty() &&
            !contains(state_.capabilities.schemes, PartitionScheme::Gpt)) {
            rows[kSchemeRow].text += " · GPT: " + reason;
        }
    }
    if (!raw && !state_.capabilities.filesystems.empty()) {
        const std::string reason = option_reason("filesystem");
        if (!reason.empty() &&
            (!contains(state_.capabilities.filesystems, FileSystemKind::Fat32) ||
             !contains(state_.capabilities.filesystems,
                       FileSystemKind::Fat16))) {
            rows[kFilesystemRow].text += " · otro FS no entra: " + reason;
        }
    }


    if (raw) {
        rows.push_back(OptionRow{"Clúster: — (raw no formatea)", false});
        rows.push_back(OptionRow{"Formato: — (raw no formatea)", false});
    } else {
        rows.push_back(OptionRow{
            "Clúster: " + cluster_label(state_.format.cluster_bytes), true});
        rows.push_back(OptionRow{
            "Formato: " + format_mode_label(state_.format.quick), true});
    }
    return rows;
}

std::string MediaApp::warning_text() const {
    if (!state_.can_write) {
        return state_.write_reason.empty()
                   ? "Se requieren privilegios para escribir la USB."
                   : state_.write_reason;
    }
    if (builtin_selected()) {
        if (state_.safety.verdict == SafetyVerdict::Rejected &&
            !state_.safety.reasons.empty()) {
            return state_.safety.reasons.front();
        }
        if (!state_.validation.issues.empty()) {
            return state_.validation.issues.front().message;
        }
        return "Imagen integrada: GPT + FAT32 + EFI incrustado, arranque UEFI.";
    }
    if (!state_.image_error.empty()) {
        return state_.image_error;
    }
    if (!state_.image_inspected) {
        return "Escribí la ruta de la imagen y pulsá Enter para inspeccionarla.";
    }
    if (state_.safety.verdict == SafetyVerdict::Rejected &&
        !state_.safety.reasons.empty()) {
        return state_.safety.reasons.front();
    }
    if (!state_.validation.issues.empty()) {
        return state_.validation.issues.front().message;
    }
    if (!state_.image.warnings.empty()) {
        return state_.image.warnings.front();
    }
    if (state_.mode == PrepMode::IsoExtract &&
        (state_.capabilities.targets.empty() ||
         state_.capabilities.schemes.empty() ||
         state_.capabilities.filesystems.empty())) {
        const std::string reason =
            option_reason("target").empty()
                ? (option_reason("scheme").empty()
                       ? option_reason("filesystem")
                       : option_reason("scheme"))
                : option_reason("target");
        if (!reason.empty()) {
            return reason;
        }
    }
    return {};
}

std::string MediaApp::warning_color() const {
    if (!state_.can_write) {
        return "BRIGHT_RED";
    }
    if (builtin_selected()) {
        if (state_.safety.verdict == SafetyVerdict::Rejected ||
            !state_.validation.issues.empty()) {
            return "BRIGHT_RED";
        }
        return "BRIGHT_YELLOW";
    }
    if (!state_.image_error.empty()) {
        return "BRIGHT_RED";
    }
    if (!state_.image_inspected) {
        return "BRIGHT_BLACK";
    }
    if (state_.safety.verdict == SafetyVerdict::Rejected ||
        !state_.validation.issues.empty()) {
        return "BRIGHT_RED";
    }
    if (!state_.image.warnings.empty()) {
        return "BRIGHT_YELLOW";
    }
    return "BRIGHT_YELLOW";
}

std::string MediaApp::hint_text() const {
    switch (state_.screen) {
    case MediaScreen::Selection:
        return "↑/↓ elige · Enter abre/elige · Tab campo · F5 actualiza · "
               "F8 exporta · F9 rail · F10 sale";
    case MediaScreen::Confirm:
        return "Espacio marca · Enter sobrescribe · Esc vuelve";
    case MediaScreen::Progress:
        if (result_ready_) {
            return "Enter vuelve · F10 sale";
        }
        return state_.progress.waiting
                   ? "Enter continúa y escribe · Esc cancela"
                   : "Esc cancela · F10 bloqueado durante la preparación";
    }
    return "";
}

MediaSelectionView MediaApp::selection_view() const {
    MediaSelectionView view;
    view.devices.reserve(devices_.size());
    for (const DeviceInfo& device : devices_) {
        view.devices.push_back(device_row(device));
    }
    view.selected_device =
        devices_.empty() ? -1 : static_cast<int>(state_.device_index);

    view.sources.push_back("★ Imagen integrada BOOTEABLE");
    view.sources.push_back(".. (subir)");
    for (const DirectoryEntry& entry : state_.source_entries) {
        if (entry.is_directory) {
            view.sources.push_back("[ " + entry.name + " ]");
        } else {
            view.sources.push_back(entry.name + "  " +
                                   format_bytes(entry.size_bytes));
        }
    }
    if (builtin_selected()) {
        view.selected_source = 0;
    } else {
        // Si la imagen elegida no está en la carpeta actual, se resalta ".."
        // para indicar que la lista está navegando otra ubicación.
        view.selected_source = 1;
        for (std::size_t index = 0; index < state_.source_entries.size();
             ++index) {
            if (state_.source_entries[index].path == state_.image_path) {
                view.selected_source = static_cast<int>(index) + 2;
                break;
            }
        }
    }
    view.source_directory =
        builtin_selected()
            ? "Fuente: imagen integrada · ↑/↓ y Enter"
            : "Fuente: " + state_.source_directory +
                  " · ↑/↓ y Enter para navegar";
    const std::vector<OptionRow> rows = option_rows();
    view.options.reserve(rows.size());
    view.option_enabled.reserve(rows.size());
    for (const OptionRow& row : rows) {
        view.options.push_back(row.text);
        view.option_enabled.push_back(row.enabled);
    }
    view.selected_option =
        std::min(static_cast<int>(state_.option_index),
                 static_cast<int>(kOptionCount) - 1);

    view.image_path = state_.image_path;
    view.label = state_.format.volume_label;

    if (!builtin_selected() && !state_.image_inspected) {
        view.capacity = "Capacidad: inspeccioná una imagen.";
    } else if (state_.capacity.ok) {
        view.capacity =
            "Capacidad: requiere " + format_bytes(state_.capacity.required_bytes) +
            " · disponible " + format_bytes(state_.capacity.available_bytes) +
            " · libre " + format_bytes(state_.capacity.free_after_bytes);
    } else {
        view.capacity = "Capacidad: " +
                        (state_.capacity.error.empty()
                             ? std::string("no se pudo calcular")
                             : state_.capacity.error);
    }

    view.warning = warning_text();
    view.warning_color = warning_color();

    if (const DeviceInfo* device = selected_device()) {
        view.prepare_text = "[ Preparar " + device->path + " ]";
    }
    view.inspect_disabled =
        builtin_selected() || state_.image_path.empty();
    view.prepare_disabled = !prepare_enabled();
    return view;
}

bool MediaApp::prepare_enabled() const {
    const bool inspected = builtin_selected() || state_.image_inspected;
    return state_.can_write && selected_device() != nullptr &&
           state_.safety.verdict != SafetyVerdict::Rejected && inspected &&
           state_.capacity.ok && state_.validation.ok();
}

MediaConfirmView MediaApp::confirm_view() const {
    MediaConfirmView view;
    const MediaConfig config =
        pending_config_.value_or(current_config());
    const DeviceInfo& device = config.device;

    view.device = "Destino: " + device.path + " | " +
                  (device.model.empty() ? "USB" : device.model) + " | " +
                  format_bytes(device.size_bytes) + " | sector " +
                  std::to_string(device.logical_sector) + " B";

    const ImageInfo& image = state_.image;
    if (config.mode == PrepMode::Builtin) {
        view.image =
            "Imagen: integrada BOOTEABLE | EFI incrustado | UEFI x86_64";
        view.config =
            "Modo: Integrado P1 | Esquema: GPT | Arranque: UEFI | FS: FAT32";
        view.format = "Etiqueta: " + config.format.volume_label +
                      " | Clúster: automático | Formato: lo define la imagen";
    } else {
        view.image = "Imagen: " +
                     (image.path.empty() ? config.image_path : image.path) +
                     " | " + image_kind_label(image.kind) + " | " +
                     format_bytes(image.size_bytes) + " | " +
                     boot_label(image.boot);

        view.config = "Modo: " + mode_label(config.mode) +
                      " | Esquema: " + scheme_label(config.scheme) +
                      " | Arranque: " + target_label(config.target) +
                      " | FS: " + filesystem_label(config.fs);

        view.format = "Etiqueta: " + config.format.volume_label +
                      " | Clúster: " +
                      cluster_label(config.format.cluster_bytes) +
                      " | Formato: " + format_mode_label(config.format.quick);
    }

    if (config.mode == PrepMode::Raw) {
        view.config = "Modo: Raw | Esquema: lo define la imagen | Arranque: " +
                      boot_label(image.boot) + " | FS: lo define la imagen";
        view.format =
            "Etiqueta: — | Clúster: — | Formato: la imagen se copia tal cual";
    }

    const CapacityEstimate capacity =
        controller_.estimate(config, state_.image);
    if (capacity.ok) {
        view.capacity = "Capacidad: requiere " +
                        format_bytes(capacity.required_bytes) +
                        " | disponible " +
                        format_bytes(capacity.available_bytes) +
                        " | libre " + format_bytes(capacity.free_after_bytes);
    } else {
        view.capacity = "Capacidad: " +
                        (capacity.error.empty() ? "no se pudo calcular"
                                                : capacity.error);
    }

    view.warning = "Se perderá todo el contenido de " + device.path +
                   ". Esta acción no se puede deshacer.";
    if (!state_.image.warnings.empty()) {
        view.warning += " " + state_.image.warnings.front();
    }
    view.status = confirm_status_;
    view.confirmed = state_.confirmed;
    return view;
}

MediaProgressView MediaApp::progress_view() const {
    MediaProgressView view;
    if (result_ready_) {
        view.kicker = "RESULTADO";
        view.title = outcome_label(state_.result.outcome);
        view.status = state_.result.message.empty() ? "(sin mensaje)"
                                                    : state_.result.message;
        view.result_color = outcome_color(state_.result.outcome);
        view.detail =
            "Bytes escritos: " + format_bytes(state_.result.bytes_written) +
            " | Sincronizado: " + (state_.result.synchronized ? "sí" : "no") +
            " | Verificado: " + (state_.result.verified ? "sí" : "no") +
            "\nSHA-256 imagen: " + short_hash(state_.result.image_sha256) +
            " | dispositivo: " + short_hash(state_.result.device_sha256);
        view.result =
            "Etapa final: " + stage_label(state_.progress.stage);
        view.percent = state_.result.outcome == PrepOutcome::Verified
                           ? 100.0
                           : static_cast<double>(state_.progress.percent);
        view.continue_text = "[ Volver ]";
        view.continue_disabled = false;
        view.cancel_disabled = true;
        view.spinner_running = false;
        view.hint = "Enter vuelve · F10 sale";
        return view;
    }

    view.kicker = "PREPARACIÓN";
    view.title = state_.progress.waiting
                     ? "Imagen lista; esperando confirmación"
                     : stage_label(state_.progress.stage);
    view.status = state_.progress.detail.empty() ? "Esperando..."
                                                 : state_.progress.detail;
    view.detail = std::to_string(state_.progress.percent) + "% · " +
                  format_bytes(state_.progress.bytes_done) + " de " +
                  format_bytes(state_.progress.bytes_total);
    view.percent = static_cast<double>(state_.progress.percent);
    view.spinner_running = controller_.running() && !state_.progress.waiting;
    if (state_.progress.waiting) {
        view.continue_text = "[ Continuar y escribir ]";
        view.continue_disabled = false;
        view.hint = "La USB todavía no se tocó.";
    } else {
        view.continue_text = "[ Continuar ]";
        view.continue_disabled = true;
        view.hint = "Esc cancela · la UI sigue respondiendo";
    }
    view.cancel_disabled = !controller_.running();
    view.result =
        "Destino: " +
        (pending_config_ ? pending_config_->device.path : std::string("-")) +
        " | Modo: " +
        mode_label(pending_config_ ? pending_config_->mode : state_.mode);
    return view;
}

void MediaApp::set_status(std::string text, StatusLevel level) {
    state_.status = std::move(text);
    state_.status_level = level;
}

guayaba::NodeRef<guayaba::ListView> MediaApp::device_list() const {
    return selection_.device_list;
}

guayaba::NodeRef<guayaba::ListView> MediaApp::source_list() const {
    return selection_.source_list;
}

guayaba::NodeRef<guayaba::PanelContainer> MediaApp::rail() const {
    return rail_.panel;
}

guayaba::NodeRef<guayaba::Control> MediaApp::rail_slot() const {
    return rail_slot_;
}

guayaba::NodeRef<guayaba::Button> MediaApp::export_button() const {
    return rail_.export_button;
}

guayaba::NodeRef<guayaba::Button> MediaApp::export_standard_button() const {
    return rail_.export_64;
}

guayaba::NodeRef<guayaba::Button> MediaApp::export_selected_button() const {
    return rail_.export_selected;
}

guayaba::NodeRef<guayaba::LineEdit> MediaApp::image_edit() const {
    return selection_.image_edit;
}

guayaba::NodeRef<guayaba::LineEdit> MediaApp::label_edit() const {
    return selection_.label_edit;
}

guayaba::NodeRef<guayaba::ListView> MediaApp::option_list() const {
    return selection_.option_list;
}

guayaba::NodeRef<guayaba::Button> MediaApp::inspect_button() const {
    return selection_.inspect;
}

guayaba::NodeRef<guayaba::Button> MediaApp::prepare_button() const {
    return selection_.prepare;
}

guayaba::NodeRef<guayaba::PanelContainer> MediaApp::selection_panel() const {
    return selection_root_;
}

guayaba::NodeRef<guayaba::SplitContainer> MediaApp::split() const {
    return selection_.split;
}

guayaba::NodeRef<guayaba::Label> MediaApp::selection_capacity() const {
    return selection_.capacity;
}

guayaba::NodeRef<guayaba::Label> MediaApp::selection_warning() const {
    return selection_.warning;
}

guayaba::NodeRef<guayaba::Label> MediaApp::status_label() const {
    return status_;
}

guayaba::NodeRef<guayaba::PanelContainer> MediaApp::confirm_panel() const {
    return confirm_root_;
}

guayaba::NodeRef<guayaba::Label> MediaApp::confirm_device() const {
    return confirm_.device;
}

guayaba::NodeRef<guayaba::Label> MediaApp::confirm_image() const {
    return confirm_.image;
}

guayaba::NodeRef<guayaba::Label> MediaApp::confirm_config() const {
    return confirm_.config;
}

guayaba::NodeRef<guayaba::Label> MediaApp::confirm_format() const {
    return confirm_.format;
}

guayaba::NodeRef<guayaba::Label> MediaApp::confirm_capacity() const {
    return confirm_.capacity;
}

guayaba::NodeRef<guayaba::Label> MediaApp::confirm_status() const {
    return confirm_.status;
}

guayaba::NodeRef<guayaba::CheckBox> MediaApp::confirm_checkbox() const {
    return confirm_.checkbox;
}

guayaba::NodeRef<guayaba::Button> MediaApp::confirm_button() const {
    return confirm_.apply;
}

guayaba::NodeRef<guayaba::PanelContainer> MediaApp::progress_panel() const {
    return progress_root_;
}

guayaba::NodeRef<guayaba::Label> MediaApp::progress_title() const {
    return progress_.title;
}

guayaba::NodeRef<guayaba::Label> MediaApp::progress_status() const {
    return progress_.status;
}

guayaba::NodeRef<guayaba::Label> MediaApp::progress_result() const {
    return progress_.result;
}

guayaba::NodeRef<guayaba::ProgressBar> MediaApp::progress_bar() const {
    return progress_.bar;
}

guayaba::NodeRef<guayaba::Button> MediaApp::continue_button() const {
    return progress_.continue_button;
}

guayaba::NodeRef<guayaba::Button> MediaApp::cancel_button() const {
    return progress_.cancel;
}

} // namespace booteable::ui
