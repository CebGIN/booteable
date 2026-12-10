#ifndef BOOTEABLE_APP_PREPRUNNER_HPP
#define BOOTEABLE_APP_PREPRUNNER_HPP

#include <atomic>
#include <filesystem>
#include <functional>
#include <string>

#include "device/IBlockDeviceSource.hpp"
#include "domain/Types.hpp"
#include "image/BootImageBuilder.hpp"

namespace booteable {

/*
    Contrato del flujo completo de preparación. Se separa de la implementación
    real para que las pruebas del controlador puedan inyectar un runner sin
    tocar hardware ni depender de /sys.
*/
class IPrepRunner {
public:
    virtual ~IPrepRunner() = default;

    // Devuelve true para continuar con la escritura y false si se canceló
    // mientras esperaba. El runner la invoca después de construir y verificar la
    // imagen, antes de abrir la USB.
    using WaitBeforeWrite = std::function<bool()>;

    virtual PrepResult run(
        const PrepConfig& config, const std::atomic_bool& cancel,
        const std::function<void(const PrepProgress&)>& progress,
        WaitBeforeWrite wait_before_write = {}) = 0;

    // Flujo de la parte 2: Builtin, Raw o IsoExtract. El valor por defecto
    // mantiene compilando a los runners históricos y devuelve un error
    // explícito en lugar de fingir éxito.
    virtual PrepResult run_media(
        const MediaPlan& plan, const std::atomic_bool& cancel,
        const std::function<void(const PrepProgress&)>& progress,
        WaitBeforeWrite wait_before_write = {}) {
        (void)plan;
        (void)cancel;
        (void)progress;
        (void)wait_before_write;
        PrepResult result;
        result.outcome = PrepOutcome::BuildError;
        result.failed_stage = PrepStage::Building;
        result.message = "El runner no soporta medios de la parte 2.";
        return result;
    }

    virtual ImageBuildResult build_image(const PrepConfig& config,
                                         const std::filesystem::path& output) = 0;
};

/*
    Runner real de WP4b: construye la imagen GPT/FAT32, la escribe con WP3b y
    verifica la relectura. El orden lo impone flash_image_to_device:
    validar identidad -> desmontar -> abrir -> escribir -> sincronizar -> verificar.

    Si PrepConfig::image_path está vacío se usa un archivo temporal que se borra
    al terminar; si viene informado (exportación) se conserva.
*/
class PrepRunner : public IPrepRunner {
public:
    explicit PrepRunner(IBlockDeviceSource& source);

    PrepResult run(
        const PrepConfig& config, const std::atomic_bool& cancel,
        const std::function<void(const PrepProgress&)>& progress,
        WaitBeforeWrite wait_before_write = {}) override;

    PrepResult run_media(
        const MediaPlan& plan, const std::atomic_bool& cancel,
        const std::function<void(const PrepProgress&)>& progress,
        WaitBeforeWrite wait_before_write = {}) override;

    ImageBuildResult build_image(const PrepConfig& config,
                                 const std::filesystem::path& output) override;

private:
    IBlockDeviceSource& source_;
};

} // namespace booteable

#endif // BOOTEABLE_APP_PREPRUNNER_HPP
