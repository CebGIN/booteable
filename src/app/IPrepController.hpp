#ifndef BOOTEABLE_APP_IPREPCONTROLLER_HPP
#define BOOTEABLE_APP_IPREPCONTROLLER_HPP

#include <string>
#include <vector>

#include "domain/Types.hpp"
#include "domain/Validation.hpp"

namespace booteable {

// Contrato que consume la UI. No enumera /sys, no abre /dev y no calcula
// geometrías: solo pide datos y dispara la preparación.
class IPrepController {
public:
    virtual ~IPrepController() = default;

    virtual std::vector<DeviceInfo> devices() = 0;
    virtual SafetyReport safety(const DeviceInfo& device) = 0;
    virtual ValidationReport validate(const PrepConfig& config) = 0;
    virtual bool start(const PrepConfig& config) = 0;
    virtual void cancel() = 0;
    virtual PrepProgress progress() const = 0;
    virtual PrepResult result() const = 0;
    virtual bool running() const = 0;

    // Extensiones de WP4 con implementación por defecto: la UI necesita saber
    // si puede escribir y exportar sin conocer root, sysfs ni /dev. El fake
    // hereda los valores permisivos; PrepController los sobrescribe.
    virtual bool can_write() const { return true; }
    virtual std::string write_block_reason() const { return {}; }

    // Pausa segura entre la imagen construida y la escritura. `waiting` es true
    // mientras el worker espera; `continue_preparation` lo despierta. Cancelar
    // también lo despierta y hace que el runner devuelva Cancelled.
    virtual bool waiting_for_continue() const { return false; }
    virtual void continue_preparation() {}
    virtual bool export_image(const PrepConfig&, std::string& error) {
        error = "El controlador no permite exportar imágenes.";
        return false;
    }

    // Exportación con la política de ruta del controlador: la UI no arma rutas
    // ni crea directorios. `image_path` recibe la ruta efectiva. `Selected`
    // replica la geometría de la USB elegida; `Standard` genera 64 MiB/512.
    virtual bool export_default_image(PrepConfig&, std::string& image_path,
                                      std::string& error,
                                      ExportGeometry = ExportGeometry::Selected) {
        image_path.clear();
        error = "El controlador no permite exportar imágenes.";
        return false;
    }

    // --- Parte 2 ---------------------------------------------------------------
    // Extensiones con implementación por defecto para no romper los
    // controladores de P1. La validación y la estimación son funciones puras del
    // dominio; el controlador real las reutiliza sin duplicar la matriz.
    virtual ImageInfo inspect_image(const std::string& path, std::string& error) {
        (void)path;
        error = "El controlador no inspecciona imágenes.";
        return {};
    }

    virtual std::vector<std::string> image_candidates(
        const std::string& directory) {
        (void)directory;
        return {};
    }

    // Navegador de imágenes de la UI unificada. Devuelve directorios y archivos
    // .iso/.img ya ordenados; la UI no recorre el sistema de archivos.
    virtual std::vector<DirectoryEntry> browse_images(
        const std::string& directory, std::string& error) {
        (void)directory;
        error = "El controlador no navega directorios.";
        return {};
    }

    // Carpeta inicial del navegador. El controlador decide la política
    // (por ejemplo $HOME) y la UI no lee variables de entorno.
    virtual std::string default_image_directory() const { return {}; }

    // Ayudas de navegación: la UI no toca std::filesystem ni arma rutas.
    virtual bool is_directory(const std::string& path) const {
        (void)path;
        return false;
    }
    virtual std::string parent_directory(const std::string& path) const {
        (void)path;
        return {};
    }

    virtual ValidationReport validate_media(
        const MediaConfig& config, const ImageInfo& image,
        const std::vector<MediaFile>& files = {}) {
        return booteable::validate_media_config(config, image, files);
    }

    virtual CapabilityReport capabilities(const ImageInfo& image,
                                          const MediaConfig& config) {
        return booteable::capabilities(image, config);
    }

    virtual CapacityEstimate estimate(const MediaConfig& config,
                                      const ImageInfo& image,
                                      const std::vector<MediaFile>& files = {}) {
        return booteable::estimate(config, image, files);
    }

    virtual bool start_media(const MediaConfig& config) {
        (void)config;
        return false;
    }
};

} // namespace booteable

#endif // BOOTEABLE_APP_IPREPCONTROLLER_HPP
