#ifndef BOOTEABLE_DEVICE_MEDIAIMAGEFLASHER_HPP
#define BOOTEABLE_DEVICE_MEDIAIMAGEFLASHER_HPP

#include <filesystem>

#include "device/DeviceFlasher.hpp"
#include "domain/Types.hpp"

namespace booteable {

/*
    Escritura de una imagen extraída (WP11/WP12). A diferencia del flasher de
    P1, la verificación es por hash de cada región del manifiesto: el volumen
    FAT de WP10 usa nombres largos y fechas propias que ImageVerifier no
    acepta, pero MediaVerifier ya validó la imagen antes de escribirla.
    Mantiene el orden: validar -> desmontar -> abrir -> escribir -> sync ->
    verificar, y solo toca las regiones con contenido.
*/
PrepResult flash_media_image_to_device(const DeviceInfo& device,
                                       const std::filesystem::path& image,
                                       const ImageManifest& expected,
                                       IDeviceWriter& writer,
                                       MountManager& mounts,
                                       const FlashCallbacks& callbacks = {});

} // namespace booteable

#endif // BOOTEABLE_DEVICE_MEDIAIMAGEFLASHER_HPP
