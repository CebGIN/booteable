#include "device/RawImageFlasher.hpp"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#include "core/Sha256.hpp"

namespace booteable {
namespace {

constexpr std::uint64_t kDefaultBlockBytes = 1ull * 1024ull * 1024ull;

PrepOutcome outcome_for_errno(int code) {
    switch (code) {
    case EACCES:
    case EPERM:
        return PrepOutcome::PermissionDenied;
    case ENODEV:
    case ENXIO:
        return PrepOutcome::Disconnected;
    case ENOSPC:
        return PrepOutcome::InsufficientSpace;
    default:
        return PrepOutcome::DeviceError;
    }
}

bool same_identity(const DeviceInfo& expected, const DeviceInfo& current) {
    return expected.path == current.path && expected.serial == current.serial &&
           expected.by_id == current.by_id &&
           expected.size_bytes == current.size_bytes &&
           expected.logical_sector == current.logical_sector;
}

// Los writers reales leen por offset; un fake puede implementar solo
// seek + read_back. La primera ruta es la habitual en PosixDeviceWriter.
bool read_region(IDeviceWriter& writer, std::uint64_t offset, char* data,
                 std::size_t bytes, std::string& error) {
    if (writer.read_at(offset, reinterpret_cast<std::byte*>(data), bytes,
                       error)) {
        return true;
    }
    if (error.find("no soporta") == std::string::npos) {
        return false;
    }
    std::string seek_error;
    if (!writer.seek(offset, seek_error)) {
        error = seek_error;
        return false;
    }
    return writer.read_back(reinterpret_cast<std::byte*>(data), bytes, error);
}

} // namespace

PrepResult flash_raw_image(const DeviceInfo& device,
                           const std::filesystem::path& image,
                           IDeviceWriter& writer, MountManager& mounts,
                           const RawFlashOptions& options,
                           const RawFlashCallbacks& callbacks) {
    PrepResult result;
    const std::uint64_t block =
        options.block_bytes != 0 ? options.block_bytes : kDefaultBlockBytes;

    const auto cancelled = [&callbacks]() {
        return callbacks.cancel != nullptr && callbacks.cancel->load();
    };

    std::uint64_t total = 0;
    const auto emit = [&callbacks, &total](PrepStage stage, std::uint64_t done,
                                          const std::string& detail) {
        if (!callbacks.progress) {
            return;
        }
        PrepProgress progress;
        progress.stage = stage;
        progress.bytes_done = done;
        progress.bytes_total = total;
        progress.percent =
            total == 0 ? 0
                       : static_cast<int>(std::min<std::uint64_t>(
                             100, done * 100 / total));
        progress.detail = detail;
        callbacks.progress(progress);
    };

    const auto fail = [&](PrepOutcome outcome, PrepStage stage,
                          std::string message, bool incomplete = false) {
        result.outcome = outcome;
        result.failed_stage = stage;
        if (incomplete && result.bytes_written > 0) {
            message += " El medio quedó incompleto.";
        }
        result.message = std::move(message);
        result.verified = false;
        writer.close();
        PrepStage terminal = PrepStage::Failed;
        if (outcome == PrepOutcome::Incomplete) {
            terminal = PrepStage::Incomplete;
        } else if (outcome == PrepOutcome::Cancelled) {
            terminal = PrepStage::Cancelled;
        }
        emit(terminal, result.bytes_written, result.message);
        return result;
    };

    if (cancelled()) {
        return fail(PrepOutcome::Cancelled, PrepStage::Validating,
                    "Preparación cancelada antes de empezar.");
    }

    std::error_code code;
    if (image.empty() || !std::filesystem::is_regular_file(image, code) ||
        code) {
        return fail(PrepOutcome::BuildError, PrepStage::Validating,
                    "No se encontró la imagen: " + image.string());
    }
    const std::uint64_t image_size = std::filesystem::file_size(image, code);
    if (code || image_size == 0) {
        return fail(PrepOutcome::BuildError, PrepStage::Validating,
                    "La imagen está vacía o no se pudo medir.");
    }
    if (device.size_bytes == 0) {
        return fail(PrepOutcome::InvalidTarget, PrepStage::Validating,
                    "El dispositivo no reporta capacidad.");
    }
    if (device.logical_sector != 512 && device.logical_sector != 4096) {
        return fail(PrepOutcome::InvalidTarget, PrepStage::Validating,
                    "Sector lógico no soportado: " +
                        std::to_string(device.logical_sector) + " bytes.");
    }
    if (image_size > device.size_bytes) {
        return fail(PrepOutcome::InsufficientSpace, PrepStage::Validating,
                    "La imagen no cabe en el destino.");
    }
    if (options.require_exact_size && image_size != device.size_bytes) {
        return fail(PrepOutcome::InvalidTarget, PrepStage::Validating,
                    "Esta imagen requiere un destino del tamaño exacto.");
    }

    const std::uint64_t tail =
        options.clear_tail && image_size < device.size_bytes
            ? device.size_bytes - image_size
            : 0;
    total = image_size + tail;

    std::string error;
    if (callbacks.refresh) {
        const std::optional<DeviceInfo> current = callbacks.refresh(device.path);
        if (!current) {
            return fail(PrepOutcome::Disconnected, PrepStage::Validating,
                        "El dispositivo desapareció antes de escribir.");
        }
        if (!same_identity(device, *current)) {
            return fail(PrepOutcome::Disconnected, PrepStage::Validating,
                        "La identidad del dispositivo cambió antes de escribir.");
        }
    }
    emit(PrepStage::Validating, 0, "Identidad y tamaño validados");

    if (cancelled()) {
        return fail(PrepOutcome::Cancelled, PrepStage::Unmounting,
                    "Preparación cancelada antes de desmontar.");
    }
    std::vector<std::string> unmounted;
    if (!mounts.unmount_all(device, unmounted, error)) {
        return fail(PrepOutcome::UnmountError, PrepStage::Unmounting, error);
    }
    emit(PrepStage::Unmounting, 0,
         unmounted.empty() ? "El destino no tenía montajes"
                           : "Desmontado: " + unmounted.front());

    if (cancelled()) {
        return fail(PrepOutcome::Cancelled, PrepStage::Opening,
                    "Preparación cancelada antes de abrir.");
    }
    if (callbacks.refresh) {
        const std::optional<DeviceInfo> current = callbacks.refresh(device.path);
        if (!current) {
            return fail(PrepOutcome::Disconnected, PrepStage::Opening,
                        "El dispositivo desapareció después de desmontar.");
        }
        if (!same_identity(device, *current)) {
            return fail(PrepOutcome::Disconnected, PrepStage::Opening,
                        "La identidad del dispositivo cambió después de "
                        "desmontar.");
        }
    }

    emit(PrepStage::Opening, 0, "Abriendo el dispositivo");
    if (!writer.open(device, error)) {
        return fail(outcome_for_errno(writer.last_errno()), PrepStage::Opening,
                    error);
    }
    if (writer.size() != 0 && writer.size() != device.size_bytes) {
        return fail(PrepOutcome::InvalidTarget, PrepStage::Opening,
                    "El destino abierto no mide lo que reportó el sistema.");
    }
    if (writer.sector_size() != 0 &&
        writer.sector_size() != device.logical_sector) {
        return fail(PrepOutcome::InvalidTarget, PrepStage::Opening,
                    "El sector real del destino no coincide con el declarado.");
    }

    std::ifstream input(image, std::ios::binary);
    if (!input) {
        return fail(PrepOutcome::BuildError, PrepStage::Writing,
                    "No se pudo abrir la imagen para leerla.");
    }

    emit(PrepStage::Writing, 0, "Copiando la imagen por bloques");
    std::vector<char> buffer(static_cast<std::size_t>(block));
    Sha256 image_hash;
    std::uint64_t done = 0;
    while (done < image_size) {
        if (cancelled()) {
            std::string ignored;
            result.synchronized = writer.sync(ignored);
            return fail(PrepOutcome::Incomplete, PrepStage::Writing,
                        "Preparación cancelada durante la escritura.", true);
        }
        const std::size_t take = static_cast<std::size_t>(
            std::min<std::uint64_t>(block, image_size - done));
        input.read(buffer.data(), static_cast<std::streamsize>(take));
        if (input.gcount() != static_cast<std::streamsize>(take)) {
            return fail(PrepOutcome::BuildError, PrepStage::Writing,
                        "La imagen terminó antes de lo esperado.", true);
        }
        image_hash.update(buffer.data(), take);
        if (!writer.write(reinterpret_cast<const std::byte*>(buffer.data()),
                          take, error)) {
            const PrepOutcome outcome = outcome_for_errno(writer.last_errno());
            std::string ignored;
            result.synchronized = writer.sync(ignored);
            result.bytes_written = writer.bytes_written() != 0
                                       ? writer.bytes_written()
                                       : done;
            return fail(outcome, PrepStage::Writing, error, true);
        }
        done += take;
        result.bytes_written = done;
        emit(PrepStage::Writing, done, "Copiando la imagen por bloques");
    }
    result.image_sha256 = image_hash.finish_hex();

    if (tail > 0) {
        std::vector<char> zeros(static_cast<std::size_t>(block), 0);
        std::uint64_t tail_done = 0;
        while (tail_done < tail) {
            if (cancelled()) {
                std::string ignored;
                result.synchronized = writer.sync(ignored);
                return fail(PrepOutcome::Incomplete, PrepStage::Writing,
                            "Preparación cancelada al limpiar la cola.", true);
            }
            const std::size_t take = static_cast<std::size_t>(
                std::min<std::uint64_t>(block, tail - tail_done));
            if (!writer.write(reinterpret_cast<const std::byte*>(zeros.data()),
                              take, error)) {
                const PrepOutcome outcome =
                    outcome_for_errno(writer.last_errno());
                std::string ignored;
                result.synchronized = writer.sync(ignored);
                return fail(outcome, PrepStage::Writing, error, true);
            }
            tail_done += take;
            result.bytes_written += take;
            emit(PrepStage::Writing, image_size + tail_done,
                 "Limpiando la cola del destino");
        }
    }

    if (cancelled()) {
        std::string ignored;
        result.synchronized = writer.sync(ignored);
        return fail(PrepOutcome::Incomplete, PrepStage::Syncing,
                    "Preparación cancelada antes de sincronizar.", true);
    }
    emit(PrepStage::Syncing, total, "Sincronizando el medio");
    if (!writer.sync(error)) {
        return fail(outcome_for_errno(writer.last_errno()), PrepStage::Syncing,
                    error, true);
    }
    result.synchronized = true;

    if (cancelled()) {
        return fail(PrepOutcome::Incomplete, PrepStage::Verifying,
                    "Preparación cancelada antes de verificar.", true);
    }
    emit(PrepStage::Verifying, total, "Releyendo y comparando el SHA-256");
    Sha256 device_hash;
    std::vector<char> read_buffer(static_cast<std::size_t>(block));
    std::uint64_t checked = 0;
    while (checked < image_size) {
        if (cancelled()) {
            return fail(PrepOutcome::Incomplete, PrepStage::Verifying,
                        "Preparación cancelada durante la verificación.", true);
        }
        const std::size_t take = static_cast<std::size_t>(
            std::min<std::uint64_t>(block, image_size - checked));
        if (!read_region(writer, checked, read_buffer.data(), take, error)) {
            return fail(PrepOutcome::DeviceError, PrepStage::Verifying, error,
                        true);
        }
        device_hash.update(read_buffer.data(), take);
        checked += take;
    }
    result.device_sha256 = device_hash.finish_hex();
    if (result.device_sha256 != result.image_sha256) {
        return fail(PrepOutcome::VerificationFailed, PrepStage::Verifying,
                    "La relectura no coincide con el SHA-256 de la imagen.",
                    true);
    }

    if (tail > 0) {
        std::uint64_t tail_checked = 0;
        while (tail_checked < tail) {
            const std::size_t take = static_cast<std::size_t>(
                std::min<std::uint64_t>(block, tail - tail_checked));
            if (!read_region(writer, image_size + tail_checked,
                             read_buffer.data(), take, error)) {
                return fail(PrepOutcome::DeviceError, PrepStage::Verifying,
                            error, true);
            }
            for (std::size_t index = 0; index < take; ++index) {
                if (read_buffer[index] != 0) {
                    return fail(PrepOutcome::VerificationFailed,
                                PrepStage::Verifying,
                                "La cola del destino no quedó limpia.", true);
                }
            }
            tail_checked += take;
        }
    }

    if (callbacks.refresh) {
        const std::optional<DeviceInfo> current = callbacks.refresh(device.path);
        if (!current) {
            return fail(PrepOutcome::Disconnected, PrepStage::Done,
                        "El dispositivo desapareció después de verificar.");
        }
        if (!same_identity(device, *current)) {
            return fail(PrepOutcome::Disconnected, PrepStage::Done,
                        "La identidad del dispositivo cambió al terminar.");
        }
    }

    writer.close();
    result.outcome = PrepOutcome::Verified;
    result.failed_stage = PrepStage::Idle;
    result.message = "La imagen se copió, sincronizó y verificó por SHA-256.";
    result.verified = true;
    emit(PrepStage::Done, total, result.message);
    return result;
}

} // namespace booteable
