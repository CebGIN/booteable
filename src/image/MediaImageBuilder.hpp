#ifndef BOOTEABLE_IMAGE_MEDIAIMAGEBUILDER_HPP
#define BOOTEABLE_IMAGE_MEDIAIMAGEBUILDER_HPP

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "domain/Types.hpp"
#include "fs/FatBuilder.hpp"
#include "partition/PartitionLayout.hpp"

namespace booteable {

// Archivo de origen para poblar el volumen extraído. `size_bytes` se puede
// dejar en cero para usar el tamaño completo del archivo desde `source_offset`.
struct MediaSourceFile {
    std::string path;
    std::filesystem::path source_path;
    std::uint64_t source_offset = 0;
    std::uint64_t size_bytes = 0;
};

struct MediaBuildRequest {
    std::filesystem::path output;
    MediaConfig config;
    std::vector<MediaSourceFile> files;
};

struct MediaBuildResult {
    bool ok = false;
    PartitionLayout layout;
    FatVolumePlan fat;
    std::vector<MediaFile> files; // ruta, tamaño y SHA-256 de origen
    ImageManifest manifest;
    std::string error;
};

/*
    Construye una imagen extraída completa:
      - una sola partición alineada a 1 MiB;
      - MBR clásico o GPT con ESP única y GPT de respaldo en el último LBA;
      - volumen FAT16/FAT32 con los archivos indicados;
      - fsync, cierre y relectura con MediaVerifier.
    El manifiesto devuelto sale de la relectura, igual que en WP2.
*/
MediaBuildResult build_media_image(const MediaBuildRequest& request);

} // namespace booteable

#endif // BOOTEABLE_IMAGE_MEDIAIMAGEBUILDER_HPP
