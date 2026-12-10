#ifndef BOOTEABLE_FS_FATLAYOUT_HPP
#define BOOTEABLE_FS_FATLAYOUT_HPP

#include <cstdint>
#include <string>

#include "domain/Types.hpp"
#include "fs/FileTree.hpp"

namespace booteable {

// Configuración de un volumen FAT independiente de la partición que lo
// contiene. `hidden_sectors` lo completa WP11 con el LBA de la partición.
struct FatVolumeSpec {
    std::uint64_t volume_bytes = 0;
    std::uint32_t sector_size = 512;
    FileSystemKind fs = FileSystemKind::Fat32;
    std::uint32_t cluster_bytes = 0;   // 0 = automático
    std::string volume_label = "BOOTEABLE";
    std::uint64_t hidden_sectors = 0;
    bool quick = true;                 // false = formato completo
};

struct FatVolumeInfo {
    FileSystemKind fs = FileSystemKind::Fat32;
    std::uint32_t sector_size = 512;
    std::uint32_t cluster_bytes = 0;
    std::uint32_t cluster_sectors = 0;
    std::uint32_t reserved_sectors = 0;
    std::uint32_t fat_count = 0;
    std::uint32_t fat_sectors = 0;
    std::uint32_t root_entries = 0;
    std::uint64_t total_sectors = 0;
    std::uint32_t cluster_count = 0;
    std::uint32_t used_clusters = 0;
    std::uint32_t root_cluster = 0;
    std::uint64_t root_dir_sectors = 0;
    std::uint64_t first_data_sector = 0;
    std::uint64_t fat_offset = 0;
    std::uint64_t fat2_offset = 0;
    std::uint64_t root_offset = 0;
    std::uint64_t data_offset = 0;
    std::uint64_t volume_bytes = 0;
    std::uint64_t hidden_sectors = 0;
    std::string volume_label;
    bool uses_fsinfo = false;
};

struct FatVolumePlan {
    FatVolumeInfo info;
    FileTree tree;                    // copia con first_cluster asignado
    std::uint64_t data_bytes = 0;
    std::uint32_t free_clusters = 0;
    std::uint32_t next_free_cluster = 0;
};

/*
    Calcula la geometría BPB/FAT de un volumen sin mirar el árbol. Se usa en
    las pruebas y en el planificador; `plan_fat_volume` es la entrada normal.
*/
bool compute_fat_geometry(const FatVolumeSpec& spec, FatVolumeInfo& info,
                          std::string& error);

// Valida una etiqueta de volumen FAT: 1..11 caracteres, ASCII imprimible en
// mayúsculas y sin caracteres reservados. La usan el constructor del medio y
// las pruebas antes de crear la imagen.
bool validate_fat_label(const std::string& label, std::string& error);

/*
    Valida el árbol, elige el tamaño de clúster y asigna clústeres contiguos a
    directorios y archivos. No escribe nada. El plan resultante se usa para
    construir y para verificar el volumen.
*/
bool plan_fat_volume(const FatVolumeSpec& spec, const FileTree& tree,
                     FatVolumePlan& plan, std::string& error);

} // namespace booteable

#endif // BOOTEABLE_FS_FATLAYOUT_HPP
