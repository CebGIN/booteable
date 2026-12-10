#include "device/MediaImageFlasher.hpp"

#include <algorithm>
#include <cerrno>
#include <fstream>
#include <limits>
#include <string>
#include <utility>
#include <vector>

#include "core/Sha256.hpp"

namespace booteable {
namespace {

constexpr std::uint64_t kChunkBytes = 1024ull * 1024ull;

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

std::uint64_t region_bytes_total(const std::vector<ImageRegion>& regions) {
    std::uint64_t total = 0;
    for (const ImageRegion& region : regions) {
        if (region.length > std::numeric_limits<std::uint64_t>::max() - total) {
            return std::numeric_limits<std::uint64_t>::max();
        }
        total += region.length;
    }
    return total;
}

} // namespace

PrepResult flash_media_image_to_device(const DeviceInfo& device,
                                       const std::filesystem::path& image,
                                       const ImageManifest& expected,
                                       IDeviceWriter& writer,
                                       MountManager& mounts,
                                       const FlashCallbacks& callbacks) {
    PrepResult result;
    result.image_sha256 = expected.manifest_sha256;

    std::vector<ImageRegion> regions = expected.regions;
    std::sort(regions.begin(), regions.end(),
              [](const ImageRegion& left, const ImageRegion& right) {
                  return left.offset < right.offset;
              });
    const std::uint64_t total = region_bytes_total(regions);

    const auto cancelled = [&callbacks]() {
        return callbacks.cancel != nullptr && callbacks.cancel->load();
    };
    const auto emit = [&callbacks, total](PrepStage stage, std::uint64_t done,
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
    if (expected.disk_bytes == 0 || regions.empty()) {
        return fail(PrepOutcome::BuildError, PrepStage::Validating,
                    "El manifiesto de la imagen está vacío.");
    }
    std::uint64_t previous_end = 0;
    for (const ImageRegion& region : regions) {
        if (region.length == 0 || region.offset > expected.disk_bytes ||
            region.length > expected.disk_bytes - region.offset ||
            region.offset < previous_end) {
            return fail(PrepOutcome::BuildError, PrepStage::Validating,
                        "El manifiesto tiene regiones inválidas o solapadas.");
        }
        previous_end = region.offset + region.length;
    }
    if (device.size_bytes != expected.disk_bytes) {
        return fail(PrepOutcome::InvalidTarget, PrepStage::Validating,
                    "La imagen y el dispositivo no tienen el mismo tamaño.");
    }
    if (device.logical_sector != 512 && device.logical_sector != 4096) {
        return fail(PrepOutcome::InvalidTarget, PrepStage::Validating,
                    "Sector lógico del dispositivo no soportado.");
    }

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
    emit(PrepStage::Validating, 0, "Identidad y manifiesto validados");

    std::vector<std::string> unmounted;
    if (!mounts.unmount_all(device, unmounted, error)) {
        return fail(PrepOutcome::UnmountError, PrepStage::Unmounting, error);
    }
    emit(PrepStage::Unmounting, 0,
         unmounted.empty() ? "El destino no tenía montajes"
                           : "Desmontado: " + unmounted.front());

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
    if (writer.size() != 0 && writer.size() != expected.disk_bytes) {
        return fail(PrepOutcome::InvalidTarget, PrepStage::Opening,
                    "El destino abierto no mide lo que reportó el sistema.");
    }

    std::ifstream input(image, std::ios::binary);
    if (!input) {
        return fail(PrepOutcome::BuildError, PrepStage::Writing,
                    "No se pudo abrir la imagen para leerla.");
    }

    emit(PrepStage::Writing, 0, "Escribiendo las regiones del medio");
    std::vector<char> buffer(static_cast<std::size_t>(kChunkBytes));
    std::uint64_t done = 0;
    for (const ImageRegion& region : regions) {
        if (cancelled()) {
            std::string ignored;
            result.synchronized = writer.sync(ignored);
            return fail(PrepOutcome::Incomplete, PrepStage::Writing,
                        "Preparación cancelada durante la escritura.", true);
        }
        if (!writer.seek(region.offset, error)) {
            const PrepOutcome outcome = outcome_for_errno(writer.last_errno());
            std::string ignored;
            result.synchronized = writer.sync(ignored);
            return fail(outcome, PrepStage::Writing, error, true);
        }
        input.seekg(static_cast<std::streamoff>(region.offset));
        if (!input) {
            return fail(PrepOutcome::BuildError, PrepStage::Writing,
                        "No se pudo posicionar la imagen en una región.", true);
        }

        std::uint64_t region_done = 0;
        while (region_done < region.length) {
            if (cancelled()) {
                std::string ignored;
                result.synchronized = writer.sync(ignored);
                return fail(PrepOutcome::Incomplete, PrepStage::Writing,
                            "Preparación cancelada durante la escritura.", true);
            }
            const std::size_t take = static_cast<std::size_t>(
                std::min<std::uint64_t>(buffer.size(),
                                        region.length - region_done));
            input.read(buffer.data(), static_cast<std::streamsize>(take));
            if (input.gcount() != static_cast<std::streamsize>(take)) {
                return fail(PrepOutcome::BuildError, PrepStage::Writing,
                            "La imagen terminó antes de lo esperado.", true);
            }
            if (!writer.write(reinterpret_cast<const std::byte*>(buffer.data()),
                              take, error)) {
                const PrepOutcome outcome =
                    outcome_for_errno(writer.last_errno());
                std::string ignored;
                result.synchronized = writer.sync(ignored);
                result.bytes_written = writer.bytes_written() != 0
                                           ? writer.bytes_written()
                                           : done;
                return fail(outcome, PrepStage::Writing, error, true);
            }
            region_done += take;
            done += take;
            result.bytes_written = done;
            emit(PrepStage::Writing, done, "Escribiendo las regiones del medio");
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
    emit(PrepStage::Verifying, total, "Releyendo y comparando el manifiesto");

    std::vector<char> read_buffer(static_cast<std::size_t>(kChunkBytes));
    for (const ImageRegion& region : regions) {
        Sha256 hash;
        std::uint64_t checked = 0;
        while (checked < region.length) {
            if (cancelled()) {
                return fail(PrepOutcome::Incomplete, PrepStage::Verifying,
                            "Preparación cancelada durante la verificación.",
                            true);
            }
            const std::size_t take = static_cast<std::size_t>(
                std::min<std::uint64_t>(read_buffer.size(),
                                        region.length - checked));
            if (!read_region(writer, region.offset + checked,
                             read_buffer.data(), take, error)) {
                return fail(PrepOutcome::DeviceError, PrepStage::Verifying,
                            error, true);
            }
            hash.update(read_buffer.data(), take);
            checked += take;
        }
        if (hash.finish_hex() != region.sha256) {
            return fail(PrepOutcome::VerificationFailed, PrepStage::Verifying,
                        "La relectura no coincide con el manifiesto.", true);
        }
    }
    result.device_sha256 = expected.manifest_sha256;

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
    result.message = "El medio se escribió, sincronizó y verificó.";
    result.verified = true;
    emit(PrepStage::Done, total, result.message);
    return result;
}

} // namespace booteable
