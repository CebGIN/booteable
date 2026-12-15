#ifndef BOOTEABLE_APP_PREPCONTROLLER_HPP
#define BOOTEABLE_APP_PREPCONTROLLER_HPP

#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "app/IPrepController.hpp"
#include "app/PrepRunner.hpp"
#include "device/IBlockDeviceSource.hpp"
#include "device/SafetyPolicy.hpp"
#include "domain/Types.hpp"

namespace booteable {

/*
    Controlador real de WP4b. Enumeración y política se consultan en el hilo de
    la UI; la preparación corre en un hilo propio y publica PrepProgress y
    PrepResult protegidos por un mutex corto.

    La cancelación es un std::atomic_bool que el runner consulta entre bloques.
    El destructor cancela y espera al hilo, de modo que no quedan descriptores ni
    montajes abiertos al cerrar la aplicación.
*/
class PrepController : public IPrepController {
public:
    using PrivilegeCheck = std::function<bool()>;

    PrepController(IBlockDeviceSource& source, IPrepRunner& runner,
                   SafetyPolicy policy = {},
                   PrivilegeCheck can_write =
                       &PrepController::default_can_write);

    ~PrepController() override;

    PrepController(const PrepController&) = delete;
    PrepController& operator=(const PrepController&) = delete;

    std::vector<DeviceInfo> devices() override;
    SafetyReport safety(const DeviceInfo& device) override;
    ValidationReport validate(const PrepConfig& config) override;
    bool start(const PrepConfig& config) override;
    void cancel() override;
    PrepProgress progress() const override;
    PrepResult result() const override;
    bool running() const override;

    bool can_write() const override;
    std::string write_block_reason() const override;
    bool waiting_for_continue() const override;
    void continue_preparation() override;
    bool export_image(const PrepConfig& config, std::string& error) override;
    bool export_default_image(PrepConfig& config, std::string& image_path,
                              std::string& error,
                              ExportGeometry geometry) override;

    // WP13. Inspección y flujo de medios de la parte 2 sobre el mismo hilo y
    // la misma pausa que el modo integrado.
    ImageInfo inspect_image(const std::string& path, std::string& error) override;
    std::vector<std::string> image_candidates(
        const std::string& directory) override;
    std::vector<DirectoryEntry> browse_images(const std::string& directory,
                                              std::string& error) override;
    std::string default_image_directory() const override;
    bool is_directory(const std::string& path) const override;
    std::string parent_directory(const std::string& path) const override;
    bool start_media(const MediaConfig& config) override;

    static bool default_can_write();

private:
    void publish_failure(PrepOutcome outcome, PrepStage stage,
                         const std::string& message);
    std::function<bool()> make_wait_before_write();
    std::function<void(const PrepProgress&)> make_progress_callback(
        std::uint64_t target_bytes);
    bool launch(std::function<PrepResult()> work, std::uint64_t target_bytes);

    IBlockDeviceSource& source_;
    IPrepRunner& runner_;
    SafetyPolicy policy_;
    PrivilegeCheck can_write_;

    std::atomic_bool running_{false};
    std::atomic_bool cancel_{false};
    std::atomic_bool waiting_{false};

    // Pausa entre construir la imagen y escribir. `continue_requested_` está
    // protegido por `wait_mutex_`; la cancelación también despierta la espera.
    std::mutex wait_mutex_;
    std::condition_variable wait_cv_;
    bool continue_requested_ = false;

    mutable std::mutex mutex_;
    PrepProgress progress_;
    PrepResult result_;

    // Última imagen inspeccionada. La UI muestra sus datos y el flujo de la
    // parte 2 reutiliza sus archivos sin volver a analizar la ISO.
    ImageInfo last_image_;
    std::vector<MediaFile> last_files_;

    std::thread worker_;
};

} // namespace booteable

#endif // BOOTEABLE_APP_PREPCONTROLLER_HPP
