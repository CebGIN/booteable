#ifndef BOOTEABLE_FS_FATBUILDER_HPP
#define BOOTEABLE_FS_FATBUILDER_HPP

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "domain/Types.hpp"

namespace booteable {

// Escritura relativa al inicio del volumen FAT. Las llamadas pueden llegar en
// cualquier orden; el constructor del medio las traduce a la partición.
using FatWriteSink = std::function<bool(std::uint64_t offset, const void* data,
                                        std::size_t length,
                                        std::string& error)>;

// Lectura de un archivo de origen, relativa al inicio del archivo.
using FatReadSource = std::function<bool(std::uint64_t offset, void* data,
                                         std::size_t length,
                                         std::string& error)>;

struct FatInputFile {
    std::string path;                  // "EFI/BOOT/BOOTX64.EFI"
    std::uint64_t size_bytes = 0;
    FatReadSource read;
};

struct FatVolumeSpec {
    FileSystemKind fs = FileSystemKind::Fat32;
    std::uint64_t volume_bytes = 0;
    std::uint32_t sector_size = 512;
    std::uint32_t cluster_bytes = 0;   // 0 = automático
    std::uint32_t root_entries = 512;  // solo FAT16
    std::uint64_t partition_first_lba = 0;
};

struct FatVolumePlan {
    bool ok = false;
    FileSystemKind fs = FileSystemKind::Fat32;
    std::uint32_t sector_size = 512;
    std::uint32_t sectors_per_cluster = 1;
    std::uint32_t cluster_bytes = 512;
    std::uint32_t reserved_sectors = 0;
    std::uint32_t fat_count = 2;
    std::uint32_t root_entries = 0;
    std::uint32_t root_dir_sectors = 0;
    std::uint32_t fat_sectors = 0;
    std::uint32_t cluster_count = 0;
    std::uint64_t total_sectors = 0;
    std::uint64_t data_start_sector = 0;
    std::uint64_t partition_first_lba = 0;
    std::string error;
};

// Calcula BPB, FAT y cantidad de clústeres para un volumen ya dimensionado.
// Elige el menor tamaño de clúster que produzca una cantidad válida para la
// familia pedida. Si no existe, devuelve `ok = false` con un motivo en español.
FatVolumePlan plan_fat_volume(const FatVolumeSpec& spec);

// Valida la etiqueta de volumen FAT: 1..11 caracteres, ASCII imprimible en
// mayúsculas y sin caracteres reservados. Se usa antes de crear la imagen.
bool validate_fat_label(const std::string& label, std::string& error);

// Escribe la FAT, el árbol de directorios y los archivos. El volumen se escribe
// de forma determinista: fechas fijas, orden alfabético y una sola cadena
// contigua por nodo.
bool write_fat_volume(const FatVolumePlan& plan, const std::string& volume_label,
                      const std::vector<FatInputFile>& files,
                      const FatWriteSink& sink, std::string& error);

// Offset del primer byte de un clúster dentro del volumen. Se usa en pruebas y
// en el verificador para localizar cadenas sin confiar en el BPB.
std::uint64_t fat_cluster_offset(const FatVolumePlan& plan,
                                 std::uint32_t cluster);

} // namespace booteable

#endif // BOOTEABLE_FS_FATBUILDER_HPP
