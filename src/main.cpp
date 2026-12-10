#include <cstring>
#include <exception>
#include <iostream>
#include <memory>

#include <guayaba/Guayaba.hpp>

#include "app/PrepController.hpp"
#include "app/PrepRunner.hpp"
#include "device/SysfsBlockDeviceSource.hpp"
#include "ui/AppScene.hpp"
#include "ui/MediaApp.hpp"

namespace {

void run_ui(std::unique_ptr<guayaba::Node> scene) {
    guayaba::SceneManager& manager = guayaba::SceneManager::get_instance();
    manager.change_scene(std::move(scene));
    manager.set_target_fps(30);
    manager.start_running();
}

} // namespace

int main(int argc, char** argv) {
    // La UI simple de la parte 2 se activa con --p2. Mientras WP13 no tenga el
    // runner de medios, la entrada por defecto conserva el flujo real de la
    // parte 1; la UI nueva se prueba headless con FakePrepController y comparte
    // los mismos contratos que usará WP13.
    bool media_ui = false;
    for (int index = 1; index < argc; ++index) {
        if (std::strcmp(argv[index], "--p2") == 0) {
            media_ui = true;
        }
    }

    booteable::SysfsBlockDeviceSource source;
    booteable::PrepRunner runner(source);
    booteable::PrepController controller(source, runner);

    try {
        if (media_ui) {
            booteable::ui::MediaApp app(controller);
            run_ui(app.build());
        } else {
            booteable::ui::AppScene app(controller);
            run_ui(app.build());
        }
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
