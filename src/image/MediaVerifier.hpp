#ifndef BOOTEABLE_IMAGE_MEDIAVERIFIER_HPP
#define BOOTEABLE_IMAGE_MEDIAVERIFIER_HPP

#include <filesystem>
#include <string>
#include <vector>

#include "domain/Types.hpp"

namespace booteable {

/*
    Verificador estructural de un medio extraído. Relee el archivo completo,
    acepta MBR clásico o GPT con una sola ESP, valida el BPB, las dos copias de
    la FAT, el árbol de directorios y el SHA-256 de cada archivo. Devuelve el
    manifiesto de regiones calculado sobre lo leído.
*/
class MediaVerifier {
public:
    bool verify(const std::filesystem::path& image,
                const std::vector<MediaFile>& expected_files,
                const std::string& expected_label, ImageManifest& out,
                std::string& error) const;

    bool verify_against(const std::filesystem::path& image,
                        const std::vector<MediaFile>& expected_files,
                        const std::string& expected_label,
                        const ImageManifest& expected, ImageManifest& out,
                        std::string& error) const;
};

} // namespace booteable

#endif // BOOTEABLE_IMAGE_MEDIAVERIFIER_HPP
