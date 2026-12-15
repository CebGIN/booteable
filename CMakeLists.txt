cmake_minimum_required(VERSION 3.20)

project(booteable
    VERSION 0.1.0
    DESCRIPTION "Preparador UEFI de USB con programa de arranque propio"
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Sin tipo de build, CMake compila sin optimización. El hashing SHA-256 y el
# copiado de ISOs grandes dependen de -O2: sin esto una extracción de Debian
# pasa de ~30 s a varios minutos.
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING
        "Tipo de build (Debug, Release, RelWithDebInfo, MinSizeRel)"
        FORCE)
    message(STATUS "Tipo de build no especificado: usando RelWithDebInfo")
endif()

if(WIN32)
    message(FATAL_ERROR
        "El preparador solo se compila en Linux: usa sysfs, ioctl de "
        "bloque y umount2.")
endif()

# --- Herramientas obligatorias ---------------------------------------------------
find_program(EFI_CXX
    NAMES x86_64-w64-mingw32-g++
    DOC "Cross-compiler de MinGW-w64 para la aplicación EFI x86_64")

if(NOT EFI_CXX)
    message(FATAL_ERROR
        "No se encontró x86_64-w64-mingw32-g++.\n"
        "Instalá MinGW-w64 para compilar BOOTX64.EFI, por ejemplo:\n"
        "  sudo apt install g++-mingw-w64-x86-64")
endif()

find_package(Python3 3.8 COMPONENTS Interpreter REQUIRED)

# --- GuayabaTUIEngine ------------------------------------------------------------
set(GUAYABA_ENGINE_DIR
    "${CMAKE_CURRENT_SOURCE_DIR}/external/GuayabaTUIEngine"
    CACHE PATH "Ruta al árbol de fuentes de GuayabaTUIEngine")

if(NOT EXISTS "${GUAYABA_ENGINE_DIR}/CMakeLists.txt")
    message(FATAL_ERROR
        "No se encontró GuayabaTUIEngine en '${GUAYABA_ENGINE_DIR}'.\n"
        "Inicializá el submódulo con:\n"
        "  git submodule update --init --recursive")
endif()

add_subdirectory(
    "${GUAYABA_ENGINE_DIR}"
    "${CMAKE_BINARY_DIR}/_deps/GuayabaTUIEngine")

# --- Avisos de compilación -------------------------------------------------------
function(booteable_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /utf8 /W4)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endfunction()

# --- Aplicación EFI --------------------------------------------------------------
set(EFI_OUTPUT_DIR "${CMAKE_BINARY_DIR}/efi")
set(EFI_BINARY "${EFI_OUTPUT_DIR}/BOOTX64.EFI")

add_custom_command(
    OUTPUT "${EFI_BINARY}"
    COMMAND "${CMAKE_COMMAND}" -E env
            "EFI_CXX=${EFI_CXX}"
            "EFI_OUTPUT=${EFI_BINARY}"
            bash "${CMAKE_CURRENT_SOURCE_DIR}/tools/build-efi.sh"
    DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/boot/main.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/boot/efi.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/boot/efi.h"
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/build-efi.sh"
    COMMENT "Compilando BOOTX64.EFI con MinGW-w64"
    VERBATIM)

# --- EFI incrustado --------------------------------------------------------------
set(GENERATED_DIR "${CMAKE_BINARY_DIR}/generated")
set(EMBEDDED_HPP "${GENERATED_DIR}/EmbeddedBootImage.hpp")
set(EMBEDDED_CPP "${GENERATED_DIR}/EmbeddedBootImage.cpp")

add_custom_command(
    OUTPUT "${EMBEDDED_HPP}" "${EMBEDDED_CPP}"
    COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tools/embed-efi.py"
            --input "${EFI_BINARY}"
            --output-dir "${GENERATED_DIR}"
    DEPENDS
        "${EFI_BINARY}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/embed-efi.py"
    COMMENT "Incrustando BOOTX64.EFI y calculando su SHA-256"
    VERBATIM)

add_custom_target(booteable_embedded DEPENDS "${EMBEDDED_CPP}")

# --- SYSLINUX incrustado ---------------------------------------------------------
# Los binarios de SYSLINUX viajan en el preparador; nunca se ejecuta `syslinux`
# en runtime. `assets/syslinux/README.md` documenta su procedencia y SHA-256.
set(SYSLINUX_ASSETS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/assets/syslinux")
set(SYSLINUX_HPP "${GENERATED_DIR}/EmbeddedSyslinux.hpp")
set(SYSLINUX_CPP "${GENERATED_DIR}/EmbeddedSyslinux.cpp")

add_custom_command(
    OUTPUT "${SYSLINUX_HPP}" "${SYSLINUX_CPP}"
    COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tools/embed-bootloaders.py"
            --assets "${SYSLINUX_ASSETS_DIR}"
            --output-dir "${GENERATED_DIR}"
    DEPENDS
        "${SYSLINUX_ASSETS_DIR}/mbr.bin"
        "${SYSLINUX_ASSETS_DIR}/ldlinux.vbr.bin"
        "${SYSLINUX_ASSETS_DIR}/ldlinux.sys.template"
        "${SYSLINUX_ASSETS_DIR}/ldlinux.c32"
        "${SYSLINUX_ASSETS_DIR}/memdisk"
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/embed-bootloaders.py"
    COMMENT "Incrustando SYSLINUX y calculando sus SHA-256"
    VERBATIM)

add_custom_target(booteable_syslinux_assets DEPENDS "${SYSLINUX_CPP}")

# El target público depende del incrustado para que el comando EFI se ejecute
# una sola vez, aunque haya varios consumidores en paralelo.
add_custom_target(bootx64_efi ALL)
add_dependencies(bootx64_efi booteable_embedded)

# --- Núcleo headless -------------------------------------------------------------
# Sin Guayaba ni UI: dominio, core, imagen, fake y el EFI incrustado.
add_library(booteable_core STATIC
    src/domain/Validation.cpp
    src/core/Crc32.cpp
    src/core/Sha256.cpp
    src/fs/FileTree.cpp
    src/fs/FatLayout.cpp
    src/fs/FatBuilder.cpp
    src/fs/FsVerifier.cpp
    src/image/ImageLayout.cpp
    src/image/GptWriter.cpp
    src/image/ImageFile.cpp
    src/image/Fat32Writer.cpp
    src/image/BootImageBuilder.cpp
    src/image/ImageVerifier.cpp
    src/image/FileImageSource.cpp
    src/image/ImageProbe.cpp
    src/iso/Iso9660.cpp
    src/iso/ElTorito.cpp
    src/partition/PartitionLayout.cpp
    src/partition/MbrWriter.cpp
    src/partition/GptWriter.cpp
    src/boot/BootProvisioner.cpp
    src/boot/UefiBoot.cpp
    src/boot/SyslinuxBoot.cpp
    src/image/MediaImageBuilder.cpp
    src/image/MediaVerifier.cpp
    src/device/DeviceIdentity.cpp
    src/device/SystemContext.cpp
    src/device/SysfsBlockDeviceSource.cpp
    src/device/SafetyPolicy.cpp
    src/device/MountManager.cpp
    src/device/PosixDeviceWriter.cpp
    src/device/FileDeviceWriter.cpp
    src/device/FaultyDeviceWriter.cpp
    src/device/DeviceFlasher.cpp
    src/device/RawImageFlasher.cpp
    src/device/MediaImageFlasher.cpp
    src/app/FakePrepController.cpp
    src/app/MediaPlanner.cpp
    src/app/PrepController.cpp
    src/app/PrepRunner.cpp
    "${EMBEDDED_CPP}"
    "${SYSLINUX_CPP}")
add_dependencies(booteable_core booteable_embedded booteable_syslinux_assets)
target_include_directories(booteable_core PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${GENERATED_DIR}")
booteable_warnings(booteable_core)

# --- UI declarativa --------------------------------------------------------------
# La estructura y el tema viven en assets/ui/ y se incrustan como texto para que
# el binario no dependa del directorio de trabajo ni de archivos en runtime.
# El formato .gscene no compone escenas, así que cada pantalla es un archivo con
# su propio root y AppScene las injerta bajo slots comunes.
set(UI_ASSETS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/assets/ui")
set(UI_SCENES
    "shell=${UI_ASSETS_DIR}/booteable.gscene"
    "rail=${UI_ASSETS_DIR}/booteable_rail.gscene"
    "main=${UI_ASSETS_DIR}/booteable_main.gscene"
    "steps=${UI_ASSETS_DIR}/booteable_steps.gscene"
    "confirm=${UI_ASSETS_DIR}/booteable_confirm.gscene"
    "result=${UI_ASSETS_DIR}/booteable_result.gscene"
    "media_select=${UI_ASSETS_DIR}/booteable_media_select.gscene"
    "media_confirm=${UI_ASSETS_DIR}/booteable_media_confirm.gscene"
    "media_progress=${UI_ASSETS_DIR}/booteable_media_progress.gscene")
set(UI_SCENE_FILES
    "${UI_ASSETS_DIR}/booteable.gscene"
    "${UI_ASSETS_DIR}/booteable_rail.gscene"
    "${UI_ASSETS_DIR}/booteable_main.gscene"
    "${UI_ASSETS_DIR}/booteable_steps.gscene"
    "${UI_ASSETS_DIR}/booteable_confirm.gscene"
    "${UI_ASSETS_DIR}/booteable_result.gscene"
    "${UI_ASSETS_DIR}/booteable_media_select.gscene"
    "${UI_ASSETS_DIR}/booteable_media_confirm.gscene"
    "${UI_ASSETS_DIR}/booteable_media_progress.gscene")
set(UI_THEME_FILE "${UI_ASSETS_DIR}/booteable.gtheme")
set(UI_ASSETS_HPP "${GENERATED_DIR}/EmbeddedUiAssets.hpp")
set(UI_ASSETS_CPP "${GENERATED_DIR}/EmbeddedUiAssets.cpp")

set(UI_SCENE_ARGS)
foreach(scene IN LISTS UI_SCENES)
    list(APPEND UI_SCENE_ARGS --scene "${scene}")
endforeach()

add_custom_command(
    OUTPUT "${UI_ASSETS_HPP}" "${UI_ASSETS_CPP}"
    COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tools/embed-ui.py"
            ${UI_SCENE_ARGS}
            --theme "${UI_THEME_FILE}"
            --output-dir "${GENERATED_DIR}"
    DEPENDS
        ${UI_SCENE_FILES}
        "${UI_THEME_FILE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/embed-ui.py"
    COMMENT "Incrustando las escenas y el tema de la UI"
    VERBATIM)

add_custom_target(booteable_ui_assets DEPENDS "${UI_ASSETS_CPP}")

# --- UI --------------------------------------------------------------------------
add_library(booteable_ui STATIC
    src/ui/AppScene.cpp
    src/ui/RailScene.cpp
    src/ui/MainScene.cpp
    src/ui/ConfirmScene.cpp
    src/ui/StepScene.cpp
    src/ui/ResultScene.cpp
    src/ui/MediaApp.cpp
    src/ui/MediaSelectionScene.cpp
    src/ui/MediaConfirmScene.cpp
    src/ui/MediaProgressScene.cpp
    src/ui/UiAssets.cpp
    src/ui/UiFormat.cpp
    "${UI_ASSETS_CPP}")
add_dependencies(booteable_ui booteable_ui_assets)
target_link_libraries(booteable_ui PUBLIC
    booteable_core
    GuayabaTUIEngine::GuayabaTUIEngine)
target_include_directories(booteable_ui PRIVATE "${GENERATED_DIR}")
booteable_warnings(booteable_ui)

# --- Aplicación TUI --------------------------------------------------------------
add_executable(booteable src/main.cpp)
target_link_libraries(booteable PRIVATE booteable_ui)
booteable_warnings(booteable)

# --- CLI headless ----------------------------------------------------------------
add_executable(booteable-image src/cli/main.cpp)
target_link_libraries(booteable-image PRIVATE booteable_core)
target_compile_definitions(booteable-image PRIVATE
    BOOTEABLE_VERSION="${PROJECT_VERSION}-wp5")
booteable_warnings(booteable-image)

# --- Pruebas ---------------------------------------------------------------------
enable_testing()

add_executable(booteable_tests
    tests/main.cpp
    tests/IsoFixture.cpp
    tests/test_validation.cpp
    tests/test_fake_controller.cpp
    tests/test_boot_matrix.cpp
    tests/test_capacity.cpp
    tests/test_iso9660.cpp
    tests/test_el_torito.cpp
    tests/test_image_probe.cpp
    tests/test_core.cpp
    tests/test_layout.cpp
    tests/test_gpt.cpp
    tests/test_fat32.cpp
    tests/test_file_tree.cpp
    tests/test_fat16.cpp
    tests/test_fat32_generic.cpp
    tests/fat_fixtures.cpp
    tests/test_image_roundtrip.cpp
    tests/test_safety_policy.cpp
    tests/test_sysfs_source.cpp
    tests/test_mount_manager.cpp
    tests/test_device_writer.cpp
    tests/test_flash.cpp
    tests/test_prep_controller.cpp
    tests/test_ui_flow.cpp
    tests/test_ui_scene.cpp
    tests/test_ui_flow_p2.cpp
    tests/test_ui_scene_p2.cpp
    tests/test_partition_layout.cpp
    tests/test_media_builder.cpp
    tests/test_boot_provisioner.cpp
    tests/test_raw_flasher.cpp
    tests/test_runner_media.cpp
    tests/test_prep_controller_p2.cpp)
target_include_directories(booteable_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/tests")
target_link_libraries(booteable_tests PRIVATE booteable_core booteable_ui)
booteable_warnings(booteable_tests)

# Cada suite se registra por separado para que CTest pueda repartirlas entre
# núcleos. `booteable_tests` sin argumentos sigue ejecutando todas.
set(BOOTEABLE_TEST_SUITES
    validation
    fake_controller
    boot_matrix
    capacity
    iso9660
    el_torito
    image_probe
    core
    layout
    gpt
    fat32
    file_tree
    fat16
    fat32_generic
    image_roundtrip
    safety_policy
    sysfs_source
    mount_manager
    device_writer
    flash
    prep_controller
    ui_flow
    ui_scene
    ui_flow_p2
    ui_scene_p2
    partition_layout
    media_builder
    boot_provisioner
    raw_flasher
    runner_media
    prep_controller_p2)

foreach(suite IN LISTS BOOTEABLE_TEST_SUITES)
    add_test(NAME test_${suite} COMMAND booteable_tests ${suite})
endforeach()

# Cabecera PE32+, subsistema EFI y ausencia de dependencias de Windows.
add_test(NAME efi_binary
    COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tools/check-efi.py"
            "${EFI_BINARY}")

# La prueba virtual se salta con código 77 si faltan QEMU u OVMF. Las pruebas
# QEMU comparten las variables de OVMF y el log serie, así que no pueden correr
# a la vez aunque CTest use varios núcleos.
add_test(NAME qemu_boot
    COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tools/run-qemu.sh" --headless)
set_tests_properties(qemu_boot PROPERTIES
    SKIP_RETURN_CODE 77
    TIMEOUT 90
    RESOURCE_LOCK qemu_ovmf
    ENVIRONMENT "BUILD_DIR=${CMAKE_BINARY_DIR};QEMU_TIMEOUT=60")

# Prueba negativa: con Secure Boot activo el PE sin firma no debe arrancar.
add_test(NAME qemu_secure_boot
    COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tools/run-qemu.sh"
            --headless --secure-boot)
set_tests_properties(qemu_secure_boot PROPERTIES
    SKIP_RETURN_CODE 77
    TIMEOUT 90
    RESOURCE_LOCK qemu_ovmf
    ENVIRONMENT "BUILD_DIR=${CMAKE_BINARY_DIR};QEMU_TIMEOUT=60")

# Prueba funcional de la CLI con imágenes de 512 y 4096.
add_test(NAME image_cli
    COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tools/test-image-cli.sh"
            "$<TARGET_FILE:booteable-image>")
set_tests_properties(image_cli PROPERTIES TIMEOUT 180)

# Prueba funcional de flash sobre un archivo regular, sin root ni hardware.
add_test(NAME flash_cli
    COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tools/test-cli-flash.sh"
            "$<TARGET_FILE:booteable-image>")
set_tests_properties(flash_cli PROPERTIES TIMEOUT 240)

# Comprobación opcional con fsck.vfat de las fixtures FAT16/FAT32. Se salta con
# código 77 si la herramienta no está instalada.
add_test(NAME fsck_fat
    COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tools/test-fsck-fat.sh"
            "$<TARGET_FILE:booteable_tests>"
            "${CMAKE_BINARY_DIR}/fat-fixtures")
set_tests_properties(fsck_fat PROPERTIES
    SKIP_RETURN_CODE 77
    TIMEOUT 120)

# Inspección headless de una ISO determinista y de una imagen raw.
add_test(NAME inspect_cli
    COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tools/test-inspect-cli.sh"
            "$<TARGET_FILE:booteable-image>"
            "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tools/make-test-iso.py")
set_tests_properties(inspect_cli PROPERTIES TIMEOUT 120)

# Arranque real desde la imagen GPT/FAT32 construida por el preparador.
add_test(NAME qemu_boot_image
    COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tools/test-qemu-image.sh"
            "$<TARGET_FILE:booteable-image>")
set_tests_properties(qemu_boot_image PROPERTIES
    SKIP_RETURN_CODE 77
    TIMEOUT 150
    RESOURCE_LOCK qemu_ovmf
    ENVIRONMENT "BUILD_DIR=${CMAKE_BINARY_DIR};QEMU_TIMEOUT=60")

# La misma prueba con sector lógico de 4096 y ESP de 260 MiB.
add_test(NAME qemu_boot_4kn
    COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tools/test-qemu-image.sh"
            "$<TARGET_FILE:booteable-image>"
            "${CMAKE_BINARY_DIR}/qemu-image-4kn.img" 4096)
set_tests_properties(qemu_boot_4kn PROPERTIES
    SKIP_RETURN_CODE 77
    TIMEOUT 240
    RESOURCE_LOCK qemu_ovmf
    ENVIRONMENT "BUILD_DIR=${CMAKE_BINARY_DIR};QEMU_TIMEOUT=60")

# WP12: extracción de una ISO real y arranque del medio resultante.
# Cada combinación cubre un criterio de salida del plan.
foreach(case IN ITEMS "uefi;gpt;fat32" "uefi;mbr;fat32"
                       "bios;mbr;fat16" "bios;mbr;fat32")
    list(GET case 0 firmware)
    list(GET case 1 scheme)
    list(GET case 2 fs)
    add_test(NAME qemu_boot_media_${firmware}_${scheme}_${fs}
        COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tools/test-qemu-boot-media.sh"
                "$<TARGET_FILE:booteable-image>"
                "${Python3_EXECUTABLE}"
                "${CMAKE_BINARY_DIR}"
                "${firmware}" "${scheme}" "${fs}")
    set_tests_properties(qemu_boot_media_${firmware}_${scheme}_${fs} PROPERTIES
        SKIP_RETURN_CODE 77
        TIMEOUT 180
        RESOURCE_LOCK qemu_ovmf
        ENVIRONMENT "BUILD_DIR=${CMAKE_BINARY_DIR};QEMU_TIMEOUT=60")
endforeach()

# WP12: rechazos del comando `media` sin llegar a QEMU.
add_test(NAME media_cli
    COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tools/test-media-cli.sh"
            "$<TARGET_FILE:booteable-image>"
            "${Python3_EXECUTABLE}"
            "${CMAKE_BINARY_DIR}")
set_tests_properties(media_cli PROPERTIES TIMEOUT 120)

# WP15: comando prepare sobre archivos regulares, sin root ni USB.
add_test(NAME prepare_cli
    COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tools/test-prepare-cli.sh"
            "$<TARGET_FILE:booteable-image>"
            "${Python3_EXECUTABLE}"
            "${CMAKE_BINARY_DIR}")
set_tests_properties(prepare_cli PROPERTIES TIMEOUT 240)

# Atajo de WP5: reparte las suites entre núcleos para cumplir el presupuesto de
# dos minutos en un equipo de cuatro núcleos.
add_custom_target(check
    COMMAND "${CMAKE_CTEST_COMMAND}" -j4 --output-on-failure
    USES_TERMINAL
    COMMENT "Ejecutando CTest en paralelo")
