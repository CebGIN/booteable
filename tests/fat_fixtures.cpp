#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <map>
#include <string>
#include <vector>

#include "core/Sha256.hpp"
#include "fs/FatBuilder.hpp"
#include "fs/FileTree.hpp"
#include "image/ImageFile.hpp"

namespace {

std::vector<std::uint8_t> make_content(std::size_t size, std::uint8_t seed) {
    std::vector<std::uint8_t> content(size);
    for (std::size_t index = 0; index < size; ++index) {
        content[index] = static_cast<std::uint8_t>(seed + index * 29u);
    }
    return content;
}

bool write_fixture(const std::filesystem::path& path,
                   const booteable::FatVolumeSpec& spec,
                   const booteable::FileTree& tree,
                   const std::map<std::string, std::vector<std::uint8_t>>& files,
                   std::string& error) {
    booteable::ImageFile image;
    if (!image.create(path, spec.volume_bytes, error)) {
        return false;
    }
    const booteable::FatSink sink =
        [&image](std::uint64_t offset, const void* data, std::size_t length,
                 std::string& write_error) {
            return image.write_at(offset, data, length, write_error);
        };
    const booteable::FatSourceReader source =
        [&files](const booteable::FileTreeNode& file, std::uint64_t offset,
                 void* data, std::size_t length, std::string& read_error) {
            const auto found = files.find(file.path);
            if (found == files.end()) {
                read_error = "Archivo de fixture no encontrado.";
                return false;
            }
            const std::vector<std::uint8_t>& content = found->second;
            if (offset > content.size() ||
                length > content.size() - offset) {
                read_error = "Lectura fuera de rango en la fixture.";
                return false;
            }
            const auto* bytes = content.data() + offset;
            for (std::size_t index = 0; index < length; ++index) {
                static_cast<std::uint8_t*>(data)[index] = bytes[index];
            }
            return true;
        };

    booteable::FatBuildResult result;
    if (!booteable::build_fat_volume(spec, tree, source, sink, {}, result)) {
        error = result.error;
        return false;
    }
    if (!image.sync(error)) {
        return false;
    }
    return image.close(error);
}

} // namespace

bool emit_fat_fixtures(const std::string& directory) {
    std::error_code ignored;
    const std::filesystem::path base(directory);
    std::filesystem::create_directories(base, ignored);

    const std::map<std::string, std::vector<std::uint8_t>> contents = {
        {"EFI/BOOT/BOOTX64.EFI", make_content(1000, 0x11)},
        {"isolinux/isolinux.cfg", make_content(120, 0x31)},
        {"dir/long-file-name.txt", make_content(700, 0x51)},
        {"README", make_content(10, 0x71)},
    };

    std::vector<booteable::MediaFile> media;
    for (const auto& item : contents) {
        booteable::MediaFile file;
        file.path = item.first;
        file.size_bytes = item.second.size();
        file.sha256 = booteable::sha256_hex(item.second.data(),
                                            item.second.size());
        media.push_back(file);
    }
    const booteable::FileTreeResult tree = booteable::build_file_tree(media);
    if (!tree.ok) {
        std::cerr << "No se pudo construir el árbol de la fixture: "
                  << tree.error << '\n';
        return false;
    }

    for (const booteable::FileSystemKind fs :
         {booteable::FileSystemKind::Fat16,
          booteable::FileSystemKind::Fat32}) {
        booteable::FatVolumeSpec spec;
        spec.fs = fs;
        spec.sector_size = 512;
        spec.volume_bytes =
            fs == booteable::FileSystemKind::Fat16 ? 4ull * 1024ull * 1024ull
                                                   : 40ull * 1024ull * 1024ull;
        spec.volume_label = "BOOTLAB";
        spec.quick = true;
        const std::filesystem::path path =
            base / (fs == booteable::FileSystemKind::Fat16 ? "fat16.img"
                                                           : "fat32.img");
        std::string error;
        if (!write_fixture(path, spec, tree.tree, contents, error)) {
            std::cerr << "No se pudo escribir " << path.string() << ": "
                      << error << '\n';
            return false;
        }
        std::cout << path.string() << '\n';
    }
    return true;
}
