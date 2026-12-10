#ifndef BOOTEABLE_FS_FSVERIFIER_HPP
#define BOOTEABLE_FS_FSVERIFIER_HPP

#include <string>

#include "domain/Types.hpp"
#include "fs/FatBuilder.hpp"
#include "fs/FatLayout.hpp"
#include "fs/FileTree.hpp"

namespace booteable {

struct FatVerifyReport {
    bool ok = false;
    FatVolumeInfo info;
    std::string error;
};

/*
    Relee un volumen FAT16/FAT32 y comprueba BPB, FSInfo, copias de la FAT,
    cadenas, directorios, LFN, tamaños, contenido y SHA-256. No escribe nada.
    El lector trabaja con offsets relativos al inicio del volumen.
*/
bool verify_fat_volume(const FatVolumeSpec& spec, const FileTree& expected,
                       const FatReader& reader, FatVerifyReport& report);

} // namespace booteable

#endif // BOOTEABLE_FS_FSVERIFIER_HPP
