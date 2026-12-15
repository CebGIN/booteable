#include "app/PrepRunner.hpp"

#include <algorithm>
#include <cerrno>
#include <exception>
#include <string>
#include <system_error>
#include <utility>

#include <unistd.h>

#include "EmbeddedBootImage.hpp"
#include "app/MediaPlanner.hpp"
#include "device/DeviceFlasher.hpp"
#include "device/MediaImageFlasher.hpp"
#include "device/MountManager.hpp"
#include "device/PosixDeviceWriter.hpp"
#include "device/RawImageFlasher.hpp"
#include "device/SafetyPolicy.hpp"
#include "domain/Validation.hpp"

namespace booteable {
namespace {

class ScopedImage {
public:
    ScopedImage(std::filesystem::path path, bool owned)
        : path_(std::move(path)), owned_(owned) {}

    ~ScopedImage() {
        if (!owned_ || path_.empty()) {
            return;
        }
        std::error_code ignored;
        std::filesystem::remove(path_, ignored);
    }

    const std::filesystem::path& path() const { return path_; }

private:
    std::filesystem::path path_;
    bool owned_ = false;
};

std::filesystem::path temporary_image_path() {
    static std::atomic<unsigned> counter{0};
    const unsigned sequence = counter.fetch_add(1);
    return std::filesystem::temp_directory_path() /
           ("booteable-" + std::to_string(static_cast<long>(::getpid())) + "-" +
            std::to_string(sequence) + ".img");
}

int mapped_percent(const PrepProgress& progress) {
    switch (progress.stage) {
    case PrepStage::Inspecting:
        return 2;
    case PrepStage::Planning:
        return 4;
    case PrepStage::Partitioning:
        return 8;
    case PrepStage::Formatting:
        return 10;
    case PrepStage::Copying:
        return 12;
    case PrepStage::ConfiguringBoot:
        return 15;
    case PrepStage::Building:
        return progress.percent;
    case PrepStage::Validating:
        return 15;
    case PrepStage::Unmounting:
        return 18;
    case PrepStage::Opening:
        return 20;
    case PrepStage::Writing:
        return 20 + progress.percent * 72 / 100;
    case PrepStage::Syncing:
        return 94;
    case PrepStage::Verifying:
        return 97;
    case PrepStage::Done:
        return 100;
    default:
        return progress.percent;
    }
}

PrepResult failure(PrepOutcome outcome, PrepStage stage, std::string message) {
    PrepResult result;
    result.outcome = outcome;
    result.failed_stage = stage;
    result.message = std::move(message);
    return result;
}

} // namespace

PrepRunner::PrepRunner(IBlockDeviceSource& source) : source_(source) {}

ImageBuildResult PrepRunner::build_image(const PrepConfig& config,
                                         const std::filesystem::path& output) {
    ImageBuildResult result;

    const ValidationReport validation = validate(config, kBootEfiSize);
    if (!validation.ok()) {
        result.error = validation.issues.front().message;
        return result;
    }

    BootImageSpec spec;
    spec.disk_bytes = config.device.size_bytes;
    spec.esp_bytes = config.esp_bytes;
    spec.volume_label = config.volume_label;
    spec.logical_sector = config.device.logical_sector;

    result = build_boot_image(output, spec, kBootEfi, kBootEfiSize);
    if (result.ok) {
        result.esp_bytes = result.layout.esp_sectors * result.layout.sector_size;
    }
    return result;
}

PrepResult PrepRunner::run(
    const PrepConfig& config, const std::atomic_bool& cancel,
    const std::function<void(const PrepProgress&)>& progress,
    WaitBeforeWrite wait_before_write) {
    const auto emit = [&progress](PrepStage stage, int percent,
                                  const std::string& detail) {
        if (!progress) {
            return;
        }
        PrepProgress value;
        value.stage = stage;
        value.percent = percent;
        value.detail = detail;
        progress(value);
    };

    if (cancel.load()) {
        return failure(PrepOutcome::Cancelled, PrepStage::Validating,
                       "Preparación cancelada antes de empezar.");
    }

    std::filesystem::path image;
    try {
        image = config.image_path.empty() ? temporary_image_path()
                                          : std::filesystem::path(config.image_path);
    } catch (const std::exception& error) {
        return failure(PrepOutcome::BuildError, PrepStage::Building,
                       std::string("No se pudo resolver el archivo temporal: ") +
                           error.what());
    }
    ScopedImage scoped_image(image, config.image_path.empty());

    try {
        const ValidationReport validation = validate(config, kBootEfiSize);
        if (!validation.ok()) {
            const std::string message = validation.issues.front().message;
            emit(PrepStage::Failed, 0, message);
            return failure(PrepOutcome::InvalidTarget, PrepStage::Validating,
                           message);
        }

        const SafetyPolicy policy;
        const SafetyReport safety =
            policy.evaluate_for_write(config.device, source_.system_context());
        if (safety.verdict == SafetyVerdict::Rejected) {
            const std::string message =
                safety.reasons.empty() ? "El destino fue rechazado."
                                       : safety.reasons.front();
            emit(PrepStage::Failed, 0, message);
            return failure(PrepOutcome::InvalidTarget, PrepStage::Validating,
                           message);
        }

        emit(PrepStage::Building, 5, "Construyendo la imagen GPT/FAT32");
        const ImageBuildResult built = build_image(config, image);
        if (!built.ok) {
            emit(PrepStage::Failed, 5, built.error);
            return failure(PrepOutcome::BuildError, PrepStage::Building,
                           built.error);
        }
        emit(PrepStage::Building, 15,
             "Imagen construida; ESP de " +
                 std::to_string(built.esp_bytes / kMib) + " MiB");

        if (cancel.load()) {
            emit(PrepStage::Cancelled, 15, "Cancelado antes de escribir");
            return failure(PrepOutcome::Cancelled, PrepStage::Building,
                           "Preparación cancelada antes de escribir.");
        }

        // Único punto de pausa real: la imagen ya está construida y verificada,
        // la USB todavía no se abrió. El worker espera a que la UI confirme.
        if (wait_before_write && !wait_before_write()) {
            emit(PrepStage::Cancelled, 15, "Cancelado antes de escribir");
            return failure(PrepOutcome::Cancelled, PrepStage::Building,
                           "Preparación cancelada antes de escribir.");
        }

        MountManager mounts;
        PosixDeviceWriter writer;
        FlashCallbacks callbacks;
        callbacks.cancel = &cancel;
        callbacks.refresh = [this](const std::string& path) {
            return source_.refresh(path);
        };
        callbacks.progress = [&emit](const PrepProgress& value) {
            emit(value.stage, mapped_percent(value), value.detail);
        };

        return flash_image_to_device(config.device, image, built.manifest,
                                     writer, mounts, callbacks);
    } catch (const std::exception& error) {
        const std::string message =
            std::string("Excepción durante la preparación: ") + error.what();
        emit(PrepStage::Failed, 0, message);
        return failure(PrepOutcome::DeviceError, PrepStage::Writing, message);
    } catch (...) {
        const std::string message =
            "Excepción desconocida durante la preparación.";
        emit(PrepStage::Failed, 0, message);
        return failure(PrepOutcome::DeviceError, PrepStage::Writing, message);
    }
}

PrepResult PrepRunner::run_media(
    const MediaPlan& plan, const std::atomic_bool& cancel,
    const std::function<void(const PrepProgress&)>& progress,
    WaitBeforeWrite wait_before_write) {
    const auto emit = [&progress](PrepStage stage, int percent,
                                  const std::string& detail) {
        if (!progress) {
            return;
        }
        PrepProgress value;
        value.stage = stage;
        value.percent = percent;
        value.detail = detail;
        progress(value);
    };
    const auto forward = [&progress](const PrepProgress& value) {
        if (!progress) {
            return;
        }
        PrepProgress mapped = value;
        mapped.percent = mapped_percent(value);
        progress(mapped);
    };

    if (cancel.load()) {
        return failure(PrepOutcome::Cancelled, PrepStage::Validating,
                       "Preparación cancelada antes de empezar.");
    }

    const ValidationReport validation =
        validate_media_config(plan.config, plan.image, plan.files);
    if (!validation.ok()) {
        const std::string message = validation.issues.front().message;
        emit(PrepStage::Failed, 0, message);
        return failure(PrepOutcome::InvalidTarget, PrepStage::Validating,
                       message);
    }

    // Un archivo regular es un destino de prueba: no hay USB que proteger y
    // la CLI ya resolvió su identidad sintética, igual que en `flash`.
    if (plan.config.device.transport != DeviceTransport::Virtual) {
        const SafetyPolicy policy;
        const SafetyReport safety = policy.evaluate_for_write(
            plan.config.device, source_.system_context());
        if (safety.verdict == SafetyVerdict::Rejected) {
            const std::string message =
                safety.reasons.empty() ? "El destino fue rechazado."
                                       : safety.reasons.front();
            emit(PrepStage::Failed, 0, message);
            return failure(PrepOutcome::InvalidTarget, PrepStage::Validating,
                           message);
        }
    }

    emit(PrepStage::Inspecting, 2, "Imagen inspeccionada y plan validado");

    if (plan.config.mode == PrepMode::Builtin) {
        PrepConfig legacy;
        legacy.device = plan.config.device;
        // Builtin construye su imagen desde el EFI incrustado: nunca debe
        // escribir sobre la ruta de la imagen elegida por el usuario.
        legacy.image_path.clear();
        legacy.volume_label = plan.config.format.volume_label;
        legacy.overwrite_confirmed = plan.config.overwrite_confirmed;
        return run(legacy, cancel, progress, wait_before_write);
    }

    if (plan.config.mode == PrepMode::Raw) {
        emit(PrepStage::Planning, 4, "Preparando la copia de la imagen");
        std::error_code code;
        if (plan.config.image_path.empty() ||
            !std::filesystem::is_regular_file(plan.config.image_path, code) ||
            code) {
            const std::string message = "No se encontró la imagen a copiar.";
            emit(PrepStage::Failed, 4, message);
            return failure(PrepOutcome::BuildError, PrepStage::Validating,
                           message);
        }
        const std::uint64_t size =
            std::filesystem::file_size(plan.config.image_path, code);
        if (code || size == 0) {
            const std::string message = "No se pudo medir la imagen.";
            emit(PrepStage::Failed, 4, message);
            return failure(PrepOutcome::BuildError, PrepStage::Validating,
                           message);
        }
        if (plan.image.size_bytes != 0 && size != plan.image.size_bytes) {
            const std::string message =
                "La imagen cambió desde que se inspeccionó.";
            emit(PrepStage::Failed, 4, message);
            return failure(PrepOutcome::InvalidTarget, PrepStage::Validating,
                           message);
        }
        if (size > plan.config.device.size_bytes) {
            const std::string message = "La imagen no cabe en el destino.";
            emit(PrepStage::Failed, 4, message);
            return failure(PrepOutcome::InsufficientSpace, PrepStage::Validating,
                           message);
        }
        if (cancel.load()) {
            return failure(PrepOutcome::Cancelled, PrepStage::Validating,
                           "Preparación cancelada antes de escribir.");
        }
        // Único punto de pausa: el archivo de origen ya está validado y la USB
        // todavía no se abrió.
        if (wait_before_write && !wait_before_write()) {
            return failure(PrepOutcome::Cancelled, PrepStage::Building,
                           "Preparación cancelada antes de escribir.");
        }

        RawFlashOptions options;
        options.require_exact_size = plan.image.requires_exact_size;
        options.clear_tail = plan.image.has_iso9660 ||
                             plan.image.kind == ImageKind::IsoHybrid;
        RawFlashCallbacks callbacks;
        callbacks.cancel = &cancel;
        if (plan.config.device.transport != DeviceTransport::Virtual) {
            callbacks.refresh = [this](const std::string& path) {
                return source_.refresh(path);
            };
        }
        callbacks.progress = forward;

        MountManager mounts;
        PosixDeviceWriter writer;
        return flash_raw_image(plan.config.device, plan.config.image_path,
                               writer, mounts, options, callbacks);
    }

    if (plan.config.mode != PrepMode::IsoExtract) {
        return failure(PrepOutcome::InvalidTarget, PrepStage::Validating,
                       "Modo de preparación no reconocido.");
    }

    emit(PrepStage::Planning, 4, "Planificando el medio extraído");
    if (cancel.load()) {
        return failure(PrepOutcome::Cancelled, PrepStage::Planning,
                       "Preparación cancelada antes de construir el medio.");
    }

    std::filesystem::path image;
    try {
        image = temporary_image_path();
    } catch (const std::exception& error) {
        return failure(PrepOutcome::BuildError, PrepStage::Planning,
                       std::string("No se pudo resolver el archivo temporal: ") +
                           error.what());
    }
    ScopedImage scoped_image(image, true);

    MediaBuildRequest request;
    std::string error;
    if (!make_media_build_request(plan, image, request, error)) {
        emit(PrepStage::Failed, 4, error);
        return failure(PrepOutcome::BuildError, PrepStage::Planning, error);
    }

    // build_media_image es síncrono: se publican las etapas que recorre antes
    // de abrir el dispositivo para que la UI no muestre un salto silencioso.
    emit(PrepStage::Partitioning, 8, "Planificando particiones y FAT");
    emit(PrepStage::Formatting, 10, "Formateando el volumen");
    emit(PrepStage::Copying, 12, "Copiando los archivos al volumen");
    emit(PrepStage::ConfiguringBoot, 15, "Preparando el cargador de arranque");
    // La construcción es síncrona: se muestra una etapa honesta y se avisa que
    // la USB todavía no se abrió. El progreso por bytes empieza al escribir.
    emit(PrepStage::Building, 15,
         "Construyendo la imagen temporal; la USB todavía no se escribió");
    const MediaBuildResult built = build_media_image(request);
    if (!built.ok) {
        emit(PrepStage::Failed, 8, built.error);
        return failure(PrepOutcome::BuildError, PrepStage::Building,
                       built.error);
    }

    if (cancel.load()) {
        return failure(PrepOutcome::Cancelled, PrepStage::Building,
                       "Preparación cancelada antes de escribir.");
    }
    if (wait_before_write && !wait_before_write()) {
        return failure(PrepOutcome::Cancelled, PrepStage::Building,
                       "Preparación cancelada antes de escribir.");
    }

    FlashCallbacks callbacks;
    callbacks.cancel = &cancel;
    if (plan.config.device.transport != DeviceTransport::Virtual) {
        callbacks.refresh = [this](const std::string& path) {
            return source_.refresh(path);
        };
    }
    callbacks.progress = forward;

    MountManager mounts;
    PosixDeviceWriter writer;
    return flash_media_image_to_device(plan.config.device, image,
                                       built.manifest, writer, mounts,
                                       callbacks);
}

} // namespace booteable
