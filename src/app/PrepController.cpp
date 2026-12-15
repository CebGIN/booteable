#include "app/PrepController.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <string>
#include <system_error>
#include <utility>

#include <unistd.h>

#include "EmbeddedBootImage.hpp"
#include "app/MediaPlanner.hpp"
#include "domain/Validation.hpp"
#include "image/FileImageSource.hpp"
#include "image/ImageProbe.hpp"

namespace booteable {
namespace {

std::string lowercase(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char value) {
                       return static_cast<char>(std::tolower(value));
                   });
    return text;
}

// El navegador muestra directorios y las extensiones que el flujo de medios
// entiende. Un archivo con otra extensión se puede escribir igual por la ruta
// manual, pero no ensucia la lista.
bool is_image_name(const std::string& name) {
    const std::string extension =
        lowercase(std::filesystem::path(name).extension().string());
    return extension == ".iso" || extension == ".img";
}

bool entry_less(const DirectoryEntry& left, const DirectoryEntry& right) {
    if (left.is_directory != right.is_directory) {
        return left.is_directory;
    }
    return lowercase(left.name) < lowercase(right.name);
}

PrepStage terminal_stage(PrepOutcome outcome) {
    switch (outcome) {
    case PrepOutcome::Verified:
        return PrepStage::Done;
    case PrepOutcome::Cancelled:
        return PrepStage::Cancelled;
    case PrepOutcome::Incomplete:
        return PrepStage::Incomplete;
    case PrepOutcome::None:
        return PrepStage::Idle;
    default:
        return PrepStage::Failed;
    }
}

} // namespace

PrepController::PrepController(IBlockDeviceSource& source, IPrepRunner& runner,
                               SafetyPolicy policy, PrivilegeCheck can_write)
    : source_(source),
      runner_(runner),
      policy_(std::move(policy)),
      can_write_(std::move(can_write)) {}

PrepController::~PrepController() {
    cancel_.store(true);
    wait_cv_.notify_all();
    if (worker_.joinable()) {
        worker_.join();
    }
}

bool PrepController::default_can_write() {
    return ::geteuid() == 0;
}

std::vector<DeviceInfo> PrepController::devices() {
    return source_.list();
}

SafetyReport PrepController::safety(const DeviceInfo& device) {
    return policy_.evaluate_for_write(device, source_.system_context());
}

ValidationReport PrepController::validate(const PrepConfig& config) {
    ValidationReport report = booteable::validate(config, kBootEfiSize);

    if (!can_write()) {
        report.issues.push_back(
            ValidationIssue{"privileges", write_block_reason()});
    }

    const SafetyReport safety_report =
        policy_.evaluate_for_write(config.device, source_.system_context());
    if (safety_report.verdict == SafetyVerdict::Rejected) {
        for (const std::string& reason : safety_report.reasons) {
            report.issues.push_back(ValidationIssue{"safety", reason});
        }
    }
    return report;
}

void PrepController::publish_failure(PrepOutcome outcome, PrepStage stage,
                                     const std::string& message) {
    std::lock_guard<std::mutex> lock(mutex_);
    result_ = PrepResult{};
    result_.outcome = outcome;
    result_.failed_stage = stage;
    result_.message = message;
    progress_.stage = stage == PrepStage::Validating ? PrepStage::Failed : stage;
    progress_.detail = message;
    progress_.waiting = false;
}

std::function<bool()> PrepController::make_wait_before_write() {
    return [this]() {
        {
            std::lock_guard<std::mutex> lock(wait_mutex_);
            continue_requested_ = false;
        }
        waiting_.store(true);
        {
            std::lock_guard<std::mutex> lock(mutex_);
            progress_.stage = PrepStage::Building;
            progress_.waiting = true;
            progress_.percent = 15;
            progress_.detail = "Imagen lista; esperando Confirmar";
        }

        std::unique_lock<std::mutex> lock(wait_mutex_);
        wait_cv_.wait(lock,
                      [this] { return continue_requested_ || cancel_.load(); });

        waiting_.store(false);
        {
            std::lock_guard<std::mutex> progress_lock(mutex_);
            progress_.waiting = false;
        }
        return !cancel_.load();
    };
}

std::function<void(const PrepProgress&)>
PrepController::make_progress_callback(std::uint64_t target_bytes) {
    return [this, target_bytes](const PrepProgress& value) {
        std::lock_guard<std::mutex> lock(mutex_);
        progress_ = value;
        progress_.waiting = false;
        if (progress_.bytes_total == 0) {
            progress_.bytes_total = target_bytes;
        }
    };
}

bool PrepController::launch(std::function<PrepResult()> work,
                            std::uint64_t target_bytes) {
    cancel_.store(false);
    waiting_.store(false);
    {
        std::lock_guard<std::mutex> lock(wait_mutex_);
        continue_requested_ = false;
    }
    {
        std::lock_guard<std::mutex> lock(mutex_);
        progress_ = PrepProgress{};
        progress_.stage = PrepStage::Validating;
        progress_.bytes_total = target_bytes;
        progress_.detail = "Preparando la escritura";
        result_ = PrepResult{};
    }

    running_.store(true);
    try {
        worker_ = std::thread([this, work = std::move(work), target_bytes]() {
            PrepResult result;
            try {
                result = work();
            } catch (const std::exception& error) {
                result = PrepResult{};
                result.outcome = PrepOutcome::DeviceError;
                result.failed_stage = PrepStage::Writing;
                result.message =
                    std::string("Excepción durante la preparación: ") +
                    error.what();
            } catch (...) {
                result = PrepResult{};
                result.outcome = PrepOutcome::DeviceError;
                result.failed_stage = PrepStage::Writing;
                result.message =
                    "Excepción desconocida durante la preparación.";
            }

            {
                std::lock_guard<std::mutex> lock(mutex_);
                result_ = result;
                progress_.stage = terminal_stage(result.outcome);
                progress_.detail = result.message;
                progress_.waiting = false;
                if (progress_.bytes_total == 0) {
                    progress_.bytes_total = target_bytes;
                }
                if (result.outcome == PrepOutcome::Verified) {
                    progress_.percent = 100;
                    progress_.bytes_done = progress_.bytes_total;
                } else if (progress_.bytes_done == 0) {
                    progress_.bytes_done = result.bytes_written;
                }
            }
            cancel_.store(false);
            running_.store(false);
        });
    } catch (const std::exception& error) {
        running_.store(false);
        publish_failure(PrepOutcome::DeviceError, PrepStage::Opening,
                        std::string("No se pudo iniciar el hilo: ") +
                            error.what());
        return false;
    }
    return true;
}

bool PrepController::start(const PrepConfig& config) {
    if (running_.load()) {
        return false;
    }
    if (worker_.joinable()) {
        worker_.join();
    }

    if (!can_write()) {
        publish_failure(PrepOutcome::PermissionDenied, PrepStage::Opening,
                        write_block_reason());
        return false;
    }
    if (!config.overwrite_confirmed) {
        publish_failure(PrepOutcome::InvalidTarget, PrepStage::Validating,
                        "Falta la casilla de confirmación de sobrescritura.");
        return false;
    }

    const SafetyReport safety_report =
        policy_.evaluate_for_write(config.device, source_.system_context());
    if (safety_report.verdict == SafetyVerdict::Rejected) {
        publish_failure(PrepOutcome::InvalidTarget, PrepStage::Validating,
                        safety_report.reasons.empty()
                            ? "El destino fue rechazado por la política."
                            : safety_report.reasons.front());
        return false;
    }

    const ValidationReport validation =
        booteable::validate(config, kBootEfiSize);
    if (!validation.ok()) {
        publish_failure(PrepOutcome::InvalidTarget, PrepStage::Validating,
                        validation.issues.front().message);
        return false;
    }

    auto work = [this, config, wait = make_wait_before_write()]() {
        return runner_.run(config, cancel_,
                           make_progress_callback(config.device.size_bytes),
                           wait);
    };
    return launch(std::move(work), config.device.size_bytes);
}

void PrepController::cancel() {
    if (running_.load()) {
        cancel_.store(true);
        wait_cv_.notify_all();
    }
}

bool PrepController::waiting_for_continue() const {
    return waiting_.load();
}

void PrepController::continue_preparation() {
    if (!waiting_.load()) {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(wait_mutex_);
        continue_requested_ = true;
    }
    wait_cv_.notify_all();
}

PrepProgress PrepController::progress() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return progress_;
}

PrepResult PrepController::result() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return result_;
}

bool PrepController::running() const {
    return running_.load();
}

bool PrepController::can_write() const {
    return can_write_ ? can_write_() : true;
}

std::string PrepController::write_block_reason() const {
    if (can_write()) {
        return {};
    }
    return "Sin permisos para escribir dispositivos. Ejecutá la TUI con sudo.";
}

bool PrepController::export_image(const PrepConfig& config, std::string& error) {
    if (config.image_path.empty()) {
        error = "Falta la ruta de salida para exportar la imagen.";
        return false;
    }
    const ImageBuildResult result =
        runner_.build_image(config, config.image_path);
    if (!result.ok) {
        error = result.error;
        return false;
    }
    return true;
}

bool PrepController::export_default_image(PrepConfig& config,
                                          std::string& image_path,
                                          std::string& error,
                                          ExportGeometry geometry) {
    std::error_code code;
    const std::filesystem::path directory = "build";
    std::filesystem::create_directories(directory, code);
    if (code) {
        error = "No se pudo crear el directorio de exportación: " + code.message();
        return false;
    }

    // La exportación estándar no depende de ninguna USB: usa la geometría del
    // ejemplo de 64 MiB/512 que también emplean la CLI y la demo. La exportación
    // seleccionada conserva tamaño, sector y etiqueta del destino elegido.
    PrepConfig target = config;
    std::string name = "booteable-export";
    if (geometry == ExportGeometry::Standard) {
        target.device.path = "(estandar)";
        target.device.size_bytes = 64ull * kMib;
        target.device.logical_sector = 512;
        target.esp_bytes = 0;
        target.overwrite_confirmed = true;
        name += "-64mib";
    } else {
        const std::size_t slash = config.device.path.find_last_of('/');
        if (slash != std::string::npos &&
            slash + 1 < config.device.path.size()) {
            name += "-" + config.device.path.substr(slash + 1);
        }
    }

    image_path = (directory / (name + ".img")).string();
    target.image_path = image_path;
    if (!export_image(target, error)) {
        return false;
    }
    config.image_path = image_path;
    return true;
}

ImageInfo PrepController::inspect_image(const std::string& path,
                                        std::string& error) {
    error.clear();
    if (path.empty()) {
        error = "Escribí la ruta de una imagen.";
        return {};
    }
    if (!last_image_.path.empty() && last_image_.path == path) {
        return last_image_;
    }

    FileImageSource source;
    if (!source.open(path, error)) {
        error = "No se pudo abrir la imagen: " + error;
        return {};
    }
    ImageInfo info;
    std::vector<MediaFile> files;
    const ImageProbe probe;
    if (!probe.probe(source, info, files, error)) {
        error = "No se pudo inspeccionar la imagen: " + error;
        return {};
    }
    info.path = path;
    last_image_ = std::move(info);
    last_files_ = std::move(files);
    return last_image_;
}

std::vector<std::string>
PrepController::image_candidates(const std::string& directory) {
    std::vector<std::string> candidates;
    if (directory.empty()) {
        return candidates;
    }
    std::error_code code;
    if (!std::filesystem::is_directory(directory, code) || code) {
        return candidates;
    }
    for (const std::filesystem::directory_entry& entry :
         std::filesystem::directory_iterator(directory, code)) {
        if (code) {
            break;
        }
        std::error_code file_code;
        if (entry.is_regular_file(file_code) && !file_code) {
            candidates.push_back(entry.path().string());
        }
    }
    std::sort(candidates.begin(), candidates.end());
    return candidates;
}

std::vector<DirectoryEntry> PrepController::browse_images(
    const std::string& directory, std::string& error) {
    std::vector<DirectoryEntry> entries;
    error.clear();
    if (directory.empty()) {
        error = "Escribí una carpeta para navegar.";
        return entries;
    }
    const std::filesystem::path root(directory);
    std::error_code code;
    if (!std::filesystem::is_directory(root, code) || code) {
        error = "No se pudo abrir la carpeta: " + directory;
        return entries;
    }

    for (const std::filesystem::directory_entry& entry :
         std::filesystem::directory_iterator(root, code)) {
        if (code) {
            break;
        }
        const std::string name = entry.path().filename().string();
        if (name.empty() || name.front() == '.') {
            continue;
        }
        std::error_code entry_code;
        if (entry.is_directory(entry_code) && !entry_code) {
            entries.push_back(
                DirectoryEntry{name, entry.path().string(), true, 0});
            continue;
        }
        if (!entry.is_regular_file(entry_code) || entry_code ||
            !is_image_name(name)) {
            continue;
        }
        const std::uint64_t size = entry.file_size(entry_code);
        entries.push_back(DirectoryEntry{name, entry.path().string(), false,
                                         entry_code ? 0 : size});
    }

    std::sort(entries.begin(), entries.end(), entry_less);
    return entries;
}

std::string PrepController::default_image_directory() const {
    if (const char* home = std::getenv("HOME")) {
        if (home[0] != '\0') {
            return home;
        }
    }
    return ".";
}

bool PrepController::is_directory(const std::string& path) const {
    std::error_code code;
    return std::filesystem::is_directory(path, code) && !code;
}

std::string PrepController::parent_directory(const std::string& path) const {
    const std::filesystem::path parent =
        std::filesystem::path(path).parent_path();
    return parent.empty() ? path : parent.string();
}

bool PrepController::start_media(const MediaConfig& config) {
    if (running_.load()) {
        return false;
    }
    if (worker_.joinable()) {
        worker_.join();
    }

    // El modo integrado conserva su camino histórico: la geometría P1 no
    // depende de la ISO elegida y no debe rechazarse por un cargador ajeno.
    if (config.mode == PrepMode::Builtin) {
        PrepConfig legacy;
        legacy.device = config.device;
        legacy.volume_label = config.format.volume_label;
        legacy.overwrite_confirmed = config.overwrite_confirmed;
        return start(legacy);
    }

    if (!can_write()) {
        publish_failure(PrepOutcome::PermissionDenied, PrepStage::Opening,
                        write_block_reason());
        return false;
    }
    if (!config.overwrite_confirmed) {
        publish_failure(
            PrepOutcome::InvalidTarget, PrepStage::Validating,
            "Falta la casilla de confirmación de sobrescritura.");
        return false;
    }

    const SafetyReport safety =
        policy_.evaluate_for_write(config.device, source_.system_context());
    if (safety.verdict == SafetyVerdict::Rejected) {
        publish_failure(PrepOutcome::InvalidTarget, PrepStage::Validating,
                        safety.reasons.empty()
                            ? "El destino fue rechazado por la política."
                            : safety.reasons.front());
        return false;
    }

    ImageInfo image = last_image_;
    std::vector<MediaFile> files = last_files_;
    if (image.path.empty() || image.path != config.image_path) {
        std::string error;
        image = inspect_image(config.image_path, error);
        files = last_files_;
        if (!error.empty()) {
            publish_failure(PrepOutcome::InvalidTarget, PrepStage::Validating,
                            error);
            return false;
        }
    }

    const ValidationReport report = validate_media(config, image, files);
    if (!report.ok()) {
        publish_failure(PrepOutcome::InvalidTarget, PrepStage::Validating,
                        report.issues.front().message);
        return false;
    }

    MediaPlanResult planned = make_media_plan(config, image, files);
    if (!planned.ok) {
        const PrepOutcome outcome = !planned.plan.capacity.ok
                                        ? PrepOutcome::InsufficientSpace
                                        : PrepOutcome::InvalidTarget;
        publish_failure(outcome, PrepStage::Validating, planned.error);
        return false;
    }

    const MediaPlan plan = std::move(planned.plan);
    const std::uint64_t target = plan.capacity.ok
                                     ? plan.capacity.required_bytes
                                     : config.device.size_bytes;
    auto wait = make_wait_before_write();
    auto work = [this, plan, wait]() {
        return runner_.run_media(
            plan, cancel_,
            make_progress_callback(plan.config.device.size_bytes), wait);
    };
    return launch(std::move(work), target);
}

} // namespace booteable
