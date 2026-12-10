#ifndef BOOTEABLE_FS_FATBUILDER_HPP
#define BOOTEABLE_FS_FATBUILDER_HPP

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>

#include "domain/Types.hpp"
#include "fs/FileTree.hpp"
#include "fs/FatLayout.hpp"

namespace booteable {

// Escritura con acceso aleatorio relativa al inicio del volumen.
using FatSink = std::function<bool(std::uint64_t offset, const void* data,
                                   std::size_t length, std::string& error)>;

// Lectura del contenido de un archivo de la imagen de origen. `offset` es
// relativo al comienzo del archivo, no al de la ISO.
using FatSourceReader = std::function<bool(const FileTreeNode& file,
                                           std::uint64_t offset, void* data,
                                           std::size_t length,
                                           std::string& error)>;

// Lectura con acceso aleatorio relativa al inicio del volumen. La usa el
// verificador.
using FatReader = std::function<bool(std::uint64_t offset, void* data,
                                     std::size_t length, std::string& error)>;

struct FatBuildHooks {
    // Devuelve false para cancelar. `done` y `total` están en bytes.
    std::function<bool(std::uint64_t done, std::uint64_t total)> progress;
};

struct FatBuildResult {
    bool ok = false;
    bool cancelled = false;
    FatVolumePlan plan;
    std::string error;
};

/*
    Construye un volumen FAT16/FAT32 con el árbol indicado. Escribe solo
    metadatos y contenido; con `quick == false` además pone a cero la región de
    datos. No verifica el resultado: eso lo hace FsVerifier.
*/
bool build_fat_volume(const FatVolumeSpec& spec, const FileTree& tree,
                      const FatSourceReader& source, const FatSink& sink,
                      const FatBuildHooks& hooks, FatBuildResult& result);

} // namespace booteable

#endif // BOOTEABLE_FS_FATBUILDER_HPP
