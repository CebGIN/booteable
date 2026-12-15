#ifndef BOOTEABLE_APP_FAKEPREPCONTROLLER_HPP
#define BOOTEABLE_APP_FAKEPREPCONTROLLER_HPP

#include <map>
#include <string>
#include <vector>

#include "app/IPrepController.hpp"

namespace booteable {

// Controlador de prueba: no toca hardware. Sirve para que la UI y los tests
// headless trabajen contra el contrato real desde WP0.
class FakePrepController : public IPrepController {
public:
    explicit FakePrepController(std::vector<DeviceInfo> devices = default_devices());

    static std::vector<DeviceInfo> default_devices();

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
    bool export_default_image(PrepConfig& config, std::string& image_path,
                              std::string& error,
                              ExportGeometry geometry) override;

    ImageInfo inspect_image(const std::string& path, std::string& error) override;
    std::vector<std::string> image_candidates(
        const std::string& directory) override;
    std::vector<DirectoryEntry> browse_images(const std::string& directory,
                                              std::string& error) override;
    std::string default_image_directory() const override;
    bool is_directory(const std::string& path) const override;
    std::string parent_directory(const std::string& path) const override;
    bool start_media(const MediaConfig& config) override;

    // Fixture del navegador: cada directorio se registra con sus entradas ya
    // ordenadas. Un directorio ausente simula un error de lectura.
    void set_directory_entries(const std::string& directory,
                               std::vector<DirectoryEntry> entries);
    void set_default_image_directory(std::string directory);

    // Permite que las pruebas de UI y validación fijen la imagen inspeccionada
    // sin leer un archivo real.
    void set_image_info(ImageInfo image);
    const ImageInfo& last_image() const { return last_image_; }
    const MediaConfig& last_media() const { return last_media_; }
    bool has_media() const { return has_media_; }

    // Último config recibido por export_default_image(); permite comprobar que
    // la UI exporta el dispositivo seleccionado sin tocar el disco.
    const PrepConfig& last_export() const { return last_export_; }
    ExportGeometry last_export_geometry() const { return last_export_geometry_; }
    bool has_export() const { return has_export_; }

    // Ayuda para las pruebas: simula un error en la etapa indicada.
    void fail_next(PrepOutcome outcome, PrepStage stage, std::string message);

    // Modo por pasos para las pruebas de la UI: start() deja el flujo en
    // Building y cada advance() avanza una etapa; así se observan progreso y
    // cancelación sin depender del tiempo real.
    void set_manual_steps(bool enabled);
    void advance();

    // Simula la pausa real después de construir la imagen. Solo aplica al modo
    // manual: start() deja el flujo en "Imagen lista" y advance() no avanza
    // hasta continue_preparation().
    void set_wait_before_write(bool enabled);

    // Permite probar la UI sin root.
    void set_can_write(bool allowed, std::string reason = {});

private:
    bool begin_run(std::uint64_t bytes_total, bool media);

    std::vector<DeviceInfo> devices_;
    PrepProgress progress_;
    PrepResult result_;
    bool running_ = false;
    bool fail_armed_ = false;
    PrepOutcome fail_outcome_ = PrepOutcome::None;
    PrepStage fail_stage_ = PrepStage::Idle;
    std::string fail_message_;
    bool manual_steps_ = false;
    bool wait_before_write_ = false;
    bool waiting_ = false;
    bool can_write_ = true;
    std::string write_block_reason_;
    PrepConfig last_export_;
    ExportGeometry last_export_geometry_ = ExportGeometry::Selected;
    bool has_export_ = false;
    ImageInfo last_image_;
    MediaConfig last_media_;
    bool has_media_ = false;
    bool media_run_ = false;
    std::map<std::string, std::vector<DirectoryEntry>> directories_;
    std::string default_directory_ = "/media/usb";
};

} // namespace booteable

#endif // BOOTEABLE_APP_FAKEPREPCONTROLLER_HPP
