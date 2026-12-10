#ifndef BOOTEABLE_APP_MEDIAPLANNER_HPP
#define BOOTEABLE_APP_MEDIAPLANNER_HPP

#include <filesystem>
#include <string>
#include <vector>

#include "domain/Types.hpp"
#include "image/MediaImageBuilder.hpp"

namespace booteable {

struct MediaPlanResult {
    bool ok = false;
    MediaPlan plan;
    std::string error;
};

/*
    Convierte la imagen inspeccionada y la configuración en un MediaPlan
    validado: comprueba la matriz de compatibilidad, calcula la capacidad y
    verifica que el cargador solicitado exista antes de escribir. No abre
    dispositivos ni construye archivos.
*/
MediaPlanResult make_media_plan(const MediaConfig& config,
                                const ImageInfo& image,
                                const std::vector<MediaFile>& files);

/*
    Prepara la petición de construcción del medio a partir de un plan ya
    validado. Las rutas de origen salen de `plan.config.image_path` y los
    offsets de `plan.files`; el plan de arranque se recalcula para que el
    constructor aplique los parches de UEFI o SYSLINUX.
*/
bool make_media_build_request(const MediaPlan& plan,
                              const std::filesystem::path& output,
                              MediaBuildRequest& request, std::string& error);

} // namespace booteable

#endif // BOOTEABLE_APP_MEDIAPLANNER_HPP
