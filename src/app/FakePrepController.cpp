#include "app/FakePrepController.hpp"

#include <filesystem>
#include <utility>
#include <vector>

#include "domain/Validation.hpp"

namespace booteable {
namespace {

std::vector<std::filesystem::path> path_components(
    const std::filesystem::path& path) {
    std::vector<std::filesystem::path> components;
    for (const std::filesystem::path& part : path.lexically_normal()) {
        if (!part.empty() && part != std::filesystem::path(".")) {
            components.push_back(part);
        }
    }
    return components;
}

// Compara componentes de ruta, no prefijos de texto: "/media/usb" no contiene
// a "/media/usb2/foto.iso". Solo se consideran archivos directamente dentro del
// directorio pedido.
bool is_direct_child(const std::filesystem::path& directory,
                     const std::filesystem::path& candidate) {
    const std::vector<std::filesystem::path> parent = path_components(directory);
    const std::vector<std::filesystem::path> child = path_components(candidate);
    if (parent.empty() || child.size() != parent.size() + 1) {
        return false;
    }
    for (std::size_t index = 0; index < parent.size(); ++index) {
        if (parent[index] != child[index]) {
            return false;
        }
    }
    return true;
}

DeviceInfo make_device(std::string path, std::string by_id, std::string model,
                       std::string serial, std::uint64_t size_bytes,
                       DeviceTransport transport, bool removable,
                       std::uint32_t logical_sector = 512) {
    DeviceInfo device;
    device.path = std::move(path);
    device.by_id = std::move(by_id);
    device.model = std::move(model);
    device.serial = std::move(serial);
    device.size_bytes = size_bytes;
    device.logical_sector = logical_sector;
    device.transport = transport;
    device.removable = removable;
    return device;
}

} // namespace

FakePrepController::FakePrepController(std::vector<DeviceInfo> devices)
    : devices_(std::move(devices)) {}

std::vector<DeviceInfo> FakePrepController::default_devices() {
    DeviceInfo usb = make_device(
        "/dev/sdb", "/dev/disk/by-id/usb-Fake_USB_16GB_0001",
        "Fake USB 3.0", "FAKE0001", 16ull * 1024ull * 1024ull * 1024ull,
        DeviceTransport::Usb, true);
    usb.partitions.push_back(DevicePartition{
        "sdb1", "/media/usb", 8ull * 1024ull * 1024ull * 1024ull, "8:17"});

    DeviceInfo small = make_device(
        "/dev/sdc", "/dev/disk/by-id/usb-Fake_USB_2GB_0002",
        "Fake USB 2.0", "FAKE0002", 2ull * 1024ull * 1024ull * 1024ull,
        DeviceTransport::Usb, true);

    DeviceInfo internal = make_device(
        "/dev/nvme0n1", "/dev/disk/by-id/nvme-Fake_SSD_0003",
        "Fake SSD", "FAKE0003", 512ull * 1024ull * 1024ull * 1024ull,
        DeviceTransport::Nvme, false);

    DeviceInfo no_serial = make_device(
        "/dev/sdd", "", "Fake USB sin serie", "",
        8ull * 1024ull * 1024ull * 1024ull, DeviceTransport::Usb, true);

    return {usb, small, internal, no_serial};
}

std::vector<DeviceInfo> FakePrepController::devices() {
    return devices_;
}

SafetyReport FakePrepController::safety(const DeviceInfo& device) {
    SafetyReport report;
    report.verdict = SafetyVerdict::Allowed;

    if (device.transport != DeviceTransport::Usb) {
        report.reasons.push_back("No es un dispositivo USB.");
    }
    if (!device.removable) {
        report.reasons.push_back("El dispositivo no es extraíble.");
    }
    if (device.serial.empty() || device.by_id.empty()) {
        report.reasons.push_back("La identidad del dispositivo no es comprobable.");
    }
    if (device.read_only) {
        report.reasons.push_back("El dispositivo está en solo lectura.");
    }
    if (!is_supported_sector(device.logical_sector)) {
        report.reasons.push_back("El sector lógico no está soportado.");
    }
    if (device.size_bytes < kMinEspBytes512) {
        report.reasons.push_back("La capacidad es demasiado pequeña.");
    }
    for (const DevicePartition& partition : device.partitions) {
        if (!partition.mount_point.empty()) {
            report.warnings.push_back("Hay particiones montadas que se desmontarán.");
            break;
        }
    }

    if (!report.reasons.empty()) {
        report.verdict = SafetyVerdict::Rejected;
    } else if (!report.warnings.empty()) {
        report.verdict = SafetyVerdict::AllowedWithWarning;
    }
    return report;
}

ValidationReport FakePrepController::validate(const PrepConfig& config) {
    return validate_config(config);
}

bool FakePrepController::start(const PrepConfig& config) {
    if (running_) {
        return false;
    }

    const ValidationReport report = validate(config);
    if (!report.ok()) {
        progress_.stage = PrepStage::Failed;
        progress_.detail = report.issues.front().message;
        result_ = PrepResult{};
        result_.outcome = PrepOutcome::InvalidTarget;
        result_.failed_stage = PrepStage::Validating;
        result_.message = report.issues.front().message;
        return false;
    }

    return begin_run(config.device.size_bytes, false);
}

bool FakePrepController::start_media(const MediaConfig& config) {
    if (running_) {
        return false;
    }

    const ValidationReport report = validate_media(config, last_image_);
    if (!report.ok()) {
        progress_.stage = PrepStage::Failed;
        progress_.detail = report.issues.front().message;
        result_ = PrepResult{};
        result_.outcome = PrepOutcome::InvalidTarget;
        result_.failed_stage = PrepStage::Validating;
        result_.message = report.issues.front().message;
        return false;
    }

    last_media_ = config;
    has_media_ = true;
    const CapacityEstimate capacity = estimate(config, last_image_);
    return begin_run(capacity.ok ? capacity.required_bytes
                                 : config.device.size_bytes,
                     true);
}

ImageInfo FakePrepController::inspect_image(const std::string& path,
                                            std::string& error) {
    error.clear();
    if (path.empty()) {
        error = "Escribí la ruta de una imagen.";
        return {};
    }
    if (last_image_.path.empty()) {
        last_image_.path = path;
    }
    if (last_image_.path != path) {
        error = "La imagen no está disponible.";
        return {};
    }
    return last_image_;
}

std::vector<std::string> FakePrepController::image_candidates(
    const std::string& directory) {
    if (directory.empty() || last_image_.path.empty()) {
        return {};
    }
    if (is_direct_child(std::filesystem::path(directory),
                        std::filesystem::path(last_image_.path))) {
        return {last_image_.path};
    }
    return {};
}

std::vector<DirectoryEntry> FakePrepController::browse_images(
    const std::string& directory, std::string& error) {
    error.clear();
    if (directory.empty()) {
        error = "Escribí una carpeta para navegar.";
        return {};
    }
    const auto found = directories_.find(directory);
    if (found == directories_.end()) {
        error = "No se pudo abrir la carpeta: " + directory;
        return {};
    }
    return found->second;
}

std::string FakePrepController::default_image_directory() const {
    return default_directory_;
}

bool FakePrepController::is_directory(const std::string& path) const {
    return directories_.find(path) != directories_.end();
}

std::string FakePrepController::parent_directory(const std::string& path) const {
    const std::filesystem::path parent =
        std::filesystem::path(path).parent_path();
    return parent.empty() ? path : parent.string();
}

void FakePrepController::set_directory_entries(
    const std::string& directory, std::vector<DirectoryEntry> entries) {
    directories_[directory] = std::move(entries);
}

void FakePrepController::set_default_image_directory(std::string directory) {
    default_directory_ = std::move(directory);
}

void FakePrepController::set_image_info(ImageInfo image) {
    last_image_ = std::move(image);
}

bool FakePrepController::begin_run(std::uint64_t bytes_total, bool media) {
    media_run_ = media;
    running_ = true;

    if (manual_steps_) {
        progress_ = PrepProgress{};
        progress_.stage = PrepStage::Building;
        progress_.percent = wait_before_write_ ? 15 : 5;
        progress_.bytes_total = bytes_total;
        progress_.detail =
            wait_before_write_
                ? (media ? "Medio listo; esperando Confirmar"
                         : "Imagen lista; esperando Confirmar")
                : (media ? "Construyendo el medio" : "Construyendo la imagen");
        progress_.waiting = wait_before_write_;
        waiting_ = wait_before_write_;
        result_ = PrepResult{};
        return true;
    }

    auto advance = [this](PrepStage stage, int percent, std::string detail) {
        progress_.stage = stage;
        progress_.percent = percent;
        progress_.detail = std::move(detail);
    };

    auto fail_here = [this](PrepStage stage) {
        if (!fail_armed_ || fail_stage_ != stage) {
            return false;
        }
        running_ = false;
        fail_armed_ = false;
        progress_.stage = PrepStage::Failed;
        result_ = PrepResult{};
        result_.outcome = fail_outcome_;
        result_.failed_stage = stage;
        result_.message = fail_message_;
        return true;
    };

    advance(PrepStage::Building, 10,
            media ? "Construyendo el medio" : "Construyendo la imagen");
    if (fail_here(PrepStage::Building)) {
        return false;
    }
    advance(PrepStage::Unmounting, 20, "Desmontando particiones");
    if (fail_here(PrepStage::Unmounting)) {
        return false;
    }
    advance(PrepStage::Opening, 30, "Abriendo el dispositivo");
    if (fail_here(PrepStage::Opening)) {
        return false;
    }
    advance(PrepStage::Writing, 60,
            media ? "Escribiendo el medio" : "Escribiendo la imagen");
    if (fail_here(PrepStage::Writing)) {
        return false;
    }
    advance(PrepStage::Syncing, 80, "Sincronizando");
    if (fail_here(PrepStage::Syncing)) {
        return false;
    }
    advance(PrepStage::Verifying, 95,
            media ? "Verificando el medio" : "Verificando la imagen");
    if (fail_here(PrepStage::Verifying)) {
        return false;
    }

    running_ = false;
    progress_.bytes_done = bytes_total;
    progress_.bytes_total = bytes_total;
    advance(PrepStage::Done, 100,
            media ? "Medio verificado" : "Imagen verificada");

    result_ = PrepResult{};
    result_.outcome = PrepOutcome::Verified;
    result_.failed_stage = PrepStage::Idle;
    result_.message =
        media ? "El medio se construyó, escribió y verificó (simulado)."
              : "La imagen se construyó, escribió y verificó (simulado).";
    result_.image_sha256 = "fake-image-sha256";
    result_.device_sha256 = "fake-image-sha256";
    result_.bytes_written = bytes_total;
    result_.synchronized = true;
    result_.verified = true;
    return true;
}

void FakePrepController::cancel() {
    if (!running_) {
        return;
    }
    const PrepStage interrupted = progress_.stage;
    running_ = false;
    waiting_ = false;
    progress_.waiting = false;
    const bool writing_started =
        interrupted == PrepStage::Writing || interrupted == PrepStage::Syncing ||
        interrupted == PrepStage::Verifying;
    progress_.stage = writing_started ? PrepStage::Incomplete
                                      : PrepStage::Cancelled;
    progress_.detail = "Cancelado por el usuario";
    result_ = PrepResult{};
    result_.outcome = writing_started ? PrepOutcome::Incomplete
                                      : PrepOutcome::Cancelled;
    result_.failed_stage = interrupted;
    result_.message = writing_started
                          ? "La preparación se canceló; la USB puede quedar "
                            "incompleta."
                          : "La preparación se canceló.";
    result_.bytes_written = progress_.bytes_done;
}

PrepProgress FakePrepController::progress() const {
    return progress_;
}

PrepResult FakePrepController::result() const {
    return result_;
}

bool FakePrepController::running() const {
    return running_;
}

void FakePrepController::fail_next(PrepOutcome outcome, PrepStage stage,
                                   std::string message) {
    fail_armed_ = true;
    fail_outcome_ = outcome;
    fail_stage_ = stage;
    fail_message_ = std::move(message);
}

void FakePrepController::set_manual_steps(bool enabled) {
    manual_steps_ = enabled;
}

void FakePrepController::set_wait_before_write(bool enabled) {
    wait_before_write_ = enabled;
}

bool FakePrepController::waiting_for_continue() const {
    return waiting_;
}

void FakePrepController::continue_preparation() {
    if (!waiting_) {
        return;
    }
    waiting_ = false;
    progress_.waiting = false;
    progress_.detail = "Continuando con la escritura";
}

void FakePrepController::advance() {
    if (!manual_steps_ || !running_ || waiting_) {
        return;
    }

    switch (progress_.stage) {
    case PrepStage::Building:
        progress_.stage = PrepStage::Unmounting;
        progress_.percent = 15;
        progress_.detail = "Desmontando particiones";
        break;
    case PrepStage::Unmounting:
        progress_.stage = PrepStage::Opening;
        progress_.percent = 30;
        progress_.detail = "Abriendo el dispositivo";
        break;
    case PrepStage::Opening:
        progress_.stage = PrepStage::Writing;
        progress_.percent = 55;
        progress_.detail =
            media_run_ ? "Escribiendo el medio" : "Escribiendo la imagen";
        break;
    case PrepStage::Writing:
        progress_.stage = PrepStage::Syncing;
        progress_.percent = 80;
        progress_.bytes_done = progress_.bytes_total / 2;
        progress_.detail = "Sincronizando";
        break;
    case PrepStage::Syncing:
        progress_.stage = PrepStage::Verifying;
        progress_.percent = 95;
        progress_.bytes_done = progress_.bytes_total;
        progress_.detail =
            media_run_ ? "Verificando el medio" : "Verificando la imagen";
        break;
    case PrepStage::Verifying:
        running_ = false;
        progress_.stage = PrepStage::Done;
        progress_.percent = 100;
        progress_.bytes_done = progress_.bytes_total;
        progress_.detail =
            media_run_ ? "Medio verificado" : "Imagen verificada";
        result_ = PrepResult{};
        result_.outcome = PrepOutcome::Verified;
        result_.failed_stage = PrepStage::Idle;
        result_.message =
            media_run_
                ? "El medio se construyó, escribió y verificó (simulado)."
                : "La imagen se construyó, escribió y verificó (simulado).";
        result_.image_sha256 = "fake-image-sha256";
        result_.device_sha256 = "fake-image-sha256";
        result_.bytes_written = progress_.bytes_total;
        result_.synchronized = true;
        result_.verified = true;
        break;
    default:
        break;
    }
}

void FakePrepController::set_can_write(bool allowed, std::string reason) {
    can_write_ = allowed;
    write_block_reason_ = std::move(reason);
}

bool FakePrepController::can_write() const {
    return can_write_;
}

std::string FakePrepController::write_block_reason() const {
    return write_block_reason_;
}

bool FakePrepController::export_default_image(PrepConfig& config,
                                              std::string& image_path,
                                              std::string& error,
                                              ExportGeometry geometry) {
    std::string name = "booteable-export";
    if (geometry == ExportGeometry::Standard) {
        config.device.path = "(estandar)";
        config.device.size_bytes = 64ull * kMib;
        config.device.logical_sector = 512;
        config.esp_bytes = 0;
        config.overwrite_confirmed = true;
        name += "-64mib";
    } else {
        const std::size_t slash = config.device.path.find_last_of('/');
        if (slash != std::string::npos &&
            slash + 1 < config.device.path.size()) {
            name += "-" + config.device.path.substr(slash + 1);
        }
    }

    image_path = "build/" + name + ".img";
    config.image_path = image_path;
    last_export_ = config;
    last_export_geometry_ = geometry;
    has_export_ = true;
    error.clear();
    return true;
}

} // namespace booteable
