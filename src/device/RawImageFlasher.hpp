#ifndef BOOTEABLE_DEVICE_RAWIMAGEFLASHER_HPP
#define BOOTEABLE_DEVICE_RAWIMAGEFLASHER_HPP

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>

#include "device/IDeviceWriter.hpp"
#include "device/MountManager.hpp"
#include "domain/Types.hpp"

namespace booteable {

/*
    Opciones del modo raw. `require_exact_size` aplica a imágenes con GPT: una
    tabla de respaldo fuera del último LBA del destino sería inválida.
    `clear_tail` limpia la cola de una imagen más corta que el medio para no
    dejar restos de tablas anteriores (ISOs e imágenes híbridas).
*/
struct RawFlashOptions {
    bool require_exact_size = false;
    bool clear_tail = false;
    std::uint64_t block_bytes = 1ull * 1024ull * 1024ull;
};

struct RawFlashCallbacks {
    // Relee la identidad antes de abrir y después de verificar. nullopt o un
    // DeviceInfo distinto significa desconexión.
    std::function<std::optional<DeviceInfo>(const std::string&)> refresh;
    const std::atomic_bool* cancel = nullptr;
    std::function<void(const PrepProgress&)> progress;
};

/*
    Copia una imagen completa al dispositivo y verifica la relectura por
    SHA-256. Respeta el orden de WP3b: validar identidad -> desmontar -> abrir
    -> escribir -> sincronizar -> verificar. La imagen se lee por bloques; el
    contenido del medio no se reserva en memoria. El escritor es inyectable,
    así que las pruebas usan un archivo regular en lugar de una USB.
*/
PrepResult flash_raw_image(const DeviceInfo& device,
                           const std::filesystem::path& image,
                           IDeviceWriter& writer, MountManager& mounts,
                           const RawFlashOptions& options = {},
                           const RawFlashCallbacks& callbacks = {});

} // namespace booteable

#endif // BOOTEABLE_DEVICE_RAWIMAGEFLASHER_HPP
