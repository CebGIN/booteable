#ifndef BOOTEABLE_BOOT_BOOTPLAN_HPP
#define BOOTEABLE_BOOT_BOOTPLAN_HPP

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "domain/Types.hpp"

namespace booteable {

// Archivo que el provisionador agrega al volumen de arranque. Si `data` no
// está vacío, el contenido ya viaja en el binario (SYSLINUX embebido) y no se
// lee de disco. En caso contrario se lee desde `source_path`, opcionalmente en
// el offset que ocupa dentro de una ISO.
struct BootFile {
    std::string path;
    std::filesystem::path source_path;
    std::uint64_t source_offset = 0;
    std::uint64_t size_bytes = 0;
    std::vector<std::uint8_t> data;
};

// Parches que el constructor del medio aplica después de planificar la FAT:
//   - código de arranque del MBR (mbr.bin), como máximo 440 bytes;
//   - código del sector de arranque del volumen (ldlinux.bss) desde el offset
//     0x5A, para conservar el BPB que escribe FatBuilder;
//   - plantilla de ldlinux.sys, que se reubica y rellena con el mapa de
//     sectores real antes de escribirla.
struct BootPatch {
    bool syslinux = false;
    std::vector<std::uint8_t> mbr_code;
    std::vector<std::uint8_t> vbr_code;
    std::vector<std::uint8_t> ldlinux_template;
    std::string ldlinux_path = "ldlinux.sys";
};

struct BootPlan {
    bool ok = false;
    bool uefi = false;
    bool syslinux = false;
    std::vector<BootFile> files;
    BootPatch patch;
    std::string error;
};

// Entrada disponible para el provisionador. Normalmente proviene del árbol de
// la ISO; las pruebas pueden apuntar a archivos locales.
struct BootInput {
    std::string path;
    std::filesystem::path source_path;
    std::uint64_t source_offset = 0;
    std::uint64_t size_bytes = 0;
};

// Petición del provisionador. `available` es el árbol visible de la ISO y
// `efi_loader_path` / `bios_config_path` permiten forzar una entrada concreta.
struct BootRequest {
    MediaConfig config;
    std::vector<BootInput> available;
    std::string efi_loader_path;
    std::string bios_config_path;
};

} // namespace booteable

#endif // BOOTEABLE_BOOT_BOOTPLAN_HPP
