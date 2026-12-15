#include <exception>
#include <iostream>
#include <memory>

#include <guayaba/Guayaba.hpp>

#include "app/PrepController.hpp"
#include "app/PrepRunner.hpp"
#include "device/SysfsBlockDeviceSource.hpp"
#include "ui/MediaApp.hpp"

namespace {

void run_ui(std::unique_ptr<guayaba::Node> scene) {
    guayaba::SceneManager& manager = guayaba::SceneManager::get_instance();
    manager.change_scene(std::move(scene));
    manager.set_target_fps(30);
    manager.start_running();
}

} // namespace

// Una sola entrada: el flujo unificado elige destino y fuente (incluida la
// imagen integrada) y lleva la preparación por las mismas pantallas. El flag
// histórico --p2 se ignora para no romper guiones existentes.
int main() {
    booteable::SysfsBlockDeviceSource source;
    booteable::PrepRunner runner(source);
    booteable::PrepController controller(source, runner);

    try {
        booteable::ui::MediaApp app(controller);
        run_ui(app.build());
    } catch (const guayaba::SceneError& error) {
        std::cerr << "Error al cargar la escena de la UI:\n" << error.what()
                  << '\n';
        return 1;
    } catch (const std::exception& error) {
        std::cerr << "Error al iniciar la UI: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
