#include "image/MediaImageBuilder.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>
#include <map>
#include <memory>
#include <system_error>
#include <vector>

#include "boot/SyslinuxBoot.hpp"
#include "core/Sha256.hpp"
#include "fs/FatBuilder.hpp"
#include "fs/FileTree.hpp"
#include "image/ImageFile.hpp"
#include "image/MediaVerifier.hpp"
#include "partition/GptWriter.hpp"
#include "partition/MbrWriter.hpp"

namespace booteable {
namespace {

constexpr std::size_t kHashChunk = 1024 * 1024;

// Archivo del medio con el contenido ya resuelto: en memoria o en disco.
// No se guarda un stream abierto por archivo: una ISO de distribución tiene
// más entradas que el límite blando de descriptores (1024) de un proceso con
// sudo. El escritor reutiliza un único stream secuencial.
struct ResolvedFile {
    MediaSourceFile spec;
};

void fail(MediaBuildResult& result, const std::string& message) {
    result.ok = false;
    result.error = message;
}

std::string lower_ascii_path(const std::string& text) {
    std::string result = text;
    std::transform(result.begin(), result.end(), result.begin(),
                   [](unsigned char character) {
                       return static_cast<char>(std::tolower(character));
                   });
    return result;
}

// El árbol puede fusionar directorios que solo difieren en mayúsculas
// (EFI/BOOT + EFI/boot). El manifiesto debe usar la misma ruta canónica que
// quedó escrita en FAT para que MediaVerifier la encuentre.
void canonicalize_manifest_paths(
    const FileTreeNode& node,
    const std::map<std::string, std::size_t>& index,
    std::vector<MediaFile>& files) {
    if (!node.directory) {
        const auto found = index.find(lower_ascii_path(node.path));
        if (found != index.end()) {
            files[found->second].path = node.path;
        }
        return;
    }
    for (const FileTreeNode& child : node.children) {
        canonicalize_manifest_paths(child, index, files);
    }
}

bool compute_source_sha(const std::filesystem::path& path,
                        std::uint64_t offset, std::uint64_t size,
                        std::string& sha, std::string& error) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        error = "No se pudo abrir '" + path.string() + "'.";
        return false;
    }
    stream.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
    if (!stream) {
        error = "No se pudo posicionar '" + path.string() + "'.";
        return false;
    }

    Sha256 hash;
    std::vector<char> buffer(kHashChunk);
    std::uint64_t remaining = size;
    while (remaining > 0) {
        const std::size_t take = static_cast<std::size_t>(
            std::min<std::uint64_t>(remaining, buffer.size()));
        stream.read(buffer.data(), static_cast<std::streamsize>(take));
        if (stream.gcount() != static_cast<std::streamsize>(take)) {
            error = "La lectura de '" + path.string() + "' quedó incompleta.";
            return false;
        }
        hash.update(buffer.data(), take);
        remaining -= take;
    }
    sha = hash.finish_hex();
    return true;
}

std::string memory_sha(const std::vector<std::uint8_t>& data) {
    return Sha256::hex(data.data(), data.size());
}

bool resolve_file(ResolvedFile& resolved, MediaFile& manifest_file,
                  std::string& error) {
    MediaSourceFile& source = resolved.spec;
    if (!source.data.empty()) {
        manifest_file.path = source.path;
        manifest_file.size_bytes = source.data.size();
        manifest_file.source_offset = 0;
        manifest_file.sha256 = memory_sha(source.data);
        return true;
    }

    std::error_code file_error;
    const std::uint64_t file_bytes =
        std::filesystem::file_size(source.source_path, file_error);
    if (file_error) {
        error = "No se pudo medir '" + source.source_path.string() +
                "': " + file_error.message();
        return false;
    }
    if (source.source_offset > file_bytes) {
        error = "El offset de '" + source.path + "' está fuera del archivo.";
        return false;
    }
    // Cero es un archivo vacío, no "hasta el final": las ISO contienen
    // entradas de tamaño cero y tratarlas como el resto del archivo hacía que
    // se leyeran cientos de MB por cada una.
    const std::uint64_t size = source.size_bytes;
    if (size > file_bytes - source.source_offset) {
        error = "El archivo '" + source.path +
                "' no tiene los bytes pedidos.";
        return false;
    }
    if (size > kFatMaxFileBytes) {
        error = "El archivo '" + source.path +
                "' supera el límite de 4 GiB − 1.";
        return false;
    }

    std::string sha;
    if (!compute_source_sha(source.source_path, source.source_offset, size,
                            sha, error)) {
        return false;
    }

    manifest_file.path = source.path;
    manifest_file.size_bytes = size;
    manifest_file.source_offset = source.source_offset;
    manifest_file.sha256 = sha;
    return true;
}

} // namespace

MediaBuildResult build_media_image(const MediaBuildRequest& request) {
    MediaBuildResult result;
    const MediaConfig& config = request.config;

    if (request.output.empty()) {
        fail(result, "Falta la ruta de salida del medio.");
        return result;
    }
    if (config.device.size_bytes == 0) {
        fail(result, "El dispositivo no reporta capacidad.");
        return result;
    }
    if (!validate_fat_label(config.format.volume_label, result.error)) {
        return result;
    }
    if (!request.boot.ok) {
        if (!request.boot.error.empty()) {
            fail(result, "El plan de arranque falló: " + request.boot.error);
            return result;
        }
        if (!request.boot.files.empty()) {
            fail(result, "El plan de arranque no está listo para escribirse.");
            return result;
        }
    }
    if (request.boot.patch.syslinux) {
        if (config.scheme != PartitionScheme::Mbr) {
            fail(result, "SYSLINUX solo se instala sobre MBR.");
            return result;
        }
        if (config.target != FirmwareTarget::Bios) {
            fail(result, "SYSLINUX solo corresponde a un destino BIOS.");
            return result;
        }
        if (config.device.logical_sector != 512) {
            fail(result, "SYSLINUX solo se admite con sectores de 512 B.");
            return result;
        }
    }

    const PartitionLayoutResult layout_result = compute_partition_layout(
        PartitionLayoutSpec{config.scheme, config.target, config.fs,
                            config.device.logical_sector,
                            config.device.size_bytes});
    if (!layout_result.ok) {
        fail(result, layout_result.error);
        return result;
    }
    result.layout = layout_result.layout;
    const PartitionGeometry* partition = result.layout.boot_partition();
    if (partition == nullptr) {
        fail(result, "La geometría no tiene una partición de arranque.");
        return result;
    }

    std::vector<MediaSourceFile> planned_files = request.files;
    for (const BootFile& file : request.boot.files) {
        MediaSourceFile source;
        source.path = file.path;
        source.source_path = file.source_path;
        source.source_offset = file.source_offset;
        source.size_bytes = file.size_bytes;
        source.data = file.data;
        // El plan de arranque manda sobre el árbol de la ISO: si trae la misma
        // ruta, reemplaza al archivo original (por ejemplo, el ldlinux.sys ya
        // parcheado o el BOOTX64.EFI canónico).
        const std::string wanted = lower_ascii_path(source.path);
        bool replaced = false;
        for (MediaSourceFile& existing : planned_files) {
            if (lower_ascii_path(existing.path) == wanted) {
                existing = std::move(source);
                replaced = true;
                break;
            }
        }
        if (!replaced) {
            planned_files.push_back(std::move(source));
        }
    }

    std::vector<ResolvedFile> resolved;
    std::map<std::string, std::size_t> index;
    resolved.reserve(planned_files.size());
    result.files.reserve(planned_files.size());

    for (MediaSourceFile& source : planned_files) {
        if (index.count(source.path) != 0) {
            fail(result, "El plan de arranque duplica el archivo '" +
                             source.path + "'.");
            return result;
        }
        // La FAT es insensible al caso y el árbol puede fusionar directorios
        // (EFI/BOOT con EFI/boot); el índice de origen usa la ruta plegada.
        index[lower_ascii_path(source.path)] = resolved.size();
        MediaFile manifest_file;
        ResolvedFile entry;
        entry.spec = std::move(source);
        if (!resolve_file(entry, manifest_file, result.error)) {
            return result;
        }
        result.files.push_back(std::move(manifest_file));
        resolved.push_back(std::move(entry));
    }

    FileTreeResult tree = build_file_tree(result.files);
    if (!tree.ok) {
        fail(result, tree.error);
        return result;
    }
    canonicalize_manifest_paths(tree.tree.root, index, result.files);

    FatVolumeSpec fat_spec;
    fat_spec.fs = config.fs;
    fat_spec.volume_bytes = partition->bytes(result.layout.sector_size);
    fat_spec.sector_size = result.layout.sector_size;
    fat_spec.cluster_bytes = config.format.cluster_bytes;
    fat_spec.volume_label = config.format.volume_label;
    fat_spec.hidden_sectors = partition->first_lba;
    fat_spec.quick = true;

    FatVolumePlan planned;
    std::string plan_error;
    if (!plan_fat_volume(fat_spec, tree.tree, planned, plan_error)) {
        fail(result, plan_error.empty() ? "No se pudo planificar el volumen FAT."
                                        : plan_error);
        return result;
    }
    result.fat = planned;

    // SYSLINUX necesita conocer el primer sector de ldlinux.sys antes de
    // escribir: el planificador FAT lo deja en clústeres contiguos.
    std::vector<std::uint8_t> ldlinux_image;
    std::uint64_t ldlinux_first_sector = 0;
    if (request.boot.patch.syslinux) {
        FileTreeNode* node =
            find_file_node(planned.tree, request.boot.patch.ldlinux_path);
        if (node == nullptr || node->directory) {
            fail(result, "El plan de arranque no incluye '" +
                             request.boot.patch.ldlinux_path + "'.");
            return result;
        }
        if (node->first_cluster == 0) {
            fail(result, "El planificador FAT no ubicó ldlinux.sys.");
            return result;
        }
        ldlinux_first_sector =
            planned.info.first_data_sector +
            (static_cast<std::uint64_t>(node->first_cluster) - 2) *
                planned.info.cluster_sectors;
        if (!patch_syslinux_ldlinux(request.boot.patch.ldlinux_template,
                                    ldlinux_first_sector, ldlinux_image,
                                    result.error)) {
            return result;
        }
        const auto found = index.find(lower_ascii_path(node->path));
        if (found == index.end()) {
            fail(result, "No se pudo parchear ldlinux.sys: ruta desconocida.");
            return result;
        }
        resolved[found->second].spec.data = ldlinux_image;
        result.files[found->second].size_bytes = ldlinux_image.size();
        const std::string ldlinux_sha = memory_sha(ldlinux_image);
        result.files[found->second].sha256 = ldlinux_sha;
        // FatBuilder comprueba el SHA del árbol antes de copiar.
        node->sha256 = ldlinux_sha;
        if (FileTreeNode* tree_node = find_file_node(tree.tree, node->path)) {
            tree_node->sha256 = ldlinux_sha;
        }
    }

    std::error_code ignored;
    if (std::filesystem::exists(request.output, ignored) &&
        !std::filesystem::is_regular_file(request.output, ignored)) {
        fail(result,
             "La salida del medio debe ser un archivo regular, no un dispositivo.");
        return result;
    }
    std::filesystem::remove(request.output, ignored);

    ImageFile image;
    std::string error;
    const bool created =
        image.create(request.output, config.device.size_bytes, error);
    bool written = false;

    const std::uint64_t partition_offset =
        partition->first_lba * result.layout.sector_size;
    const FatSink sink = [&image, partition_offset](
                             std::uint64_t offset, const void* data,
                             std::size_t length, std::string& sink_error) {
        return image.write_at(partition_offset + offset, data, length,
                              sink_error);
    };
    // Un solo stream para todos los archivos de una misma ISO. El recorrido de
    // write_files es secuencial por archivo, así que alcanza con reposicionar.
    struct SourceCache {
        std::ifstream stream;
        std::filesystem::path path;
    } source_cache;

    const auto read_disk_source =
        [&source_cache](const ResolvedFile& entry, std::uint64_t offset,
                        void* data, std::size_t length,
                        std::string& read_error) {
            const std::filesystem::path& path = entry.spec.source_path;
            if (!source_cache.stream.is_open() || source_cache.path != path) {
                source_cache.stream.close();
                source_cache.stream.clear();
                source_cache.stream.open(path, std::ios::binary);
                if (!source_cache.stream) {
                    read_error = "No se pudo abrir '" + path.string() + "'.";
                    return false;
                }
                source_cache.path = path;
            }
            source_cache.stream.clear();
            source_cache.stream.seekg(
                static_cast<std::streamoff>(entry.spec.source_offset + offset),
                std::ios::beg);
            if (!source_cache.stream) {
                read_error = "No se pudo posicionar el archivo de origen.";
                return false;
            }
            source_cache.stream.read(static_cast<char*>(data),
                                     static_cast<std::streamsize>(length));
            if (source_cache.stream.gcount() !=
                static_cast<std::streamsize>(length)) {
                read_error = "La lectura del archivo de origen quedó incompleta.";
                return false;
            }
            return true;
        };

    const FatSourceReader source =
        [&resolved, &index, &read_disk_source](
            const FileTreeNode& file, std::uint64_t offset, void* data,
            std::size_t length, std::string& read_error) {
            const auto found = index.find(lower_ascii_path(file.path));
            if (found == index.end()) {
                read_error = "Archivo de origen no encontrado: " + file.path;
                return false;
            }
            const ResolvedFile& entry = resolved[found->second];
            if (!entry.spec.data.empty()) {
                if (offset > entry.spec.data.size() ||
                    length > entry.spec.data.size() - offset) {
                    read_error = "Lectura fuera del archivo en memoria: " +
                                 file.path;
                    return false;
                }
                std::memcpy(data, entry.spec.data.data() + offset, length);
                return true;
            }
            return read_disk_source(entry, offset, data, length, read_error);
        };

    const auto write_volume = [&]() {
        FatBuildResult built;
        if (!build_fat_volume(fat_spec, tree.tree, source, sink, {}, built)) {
            error = built.error.empty() ? "No se pudo escribir el volumen FAT."
                                        : built.error;
            return false;
        }
        result.fat = built.plan;
        return true;
    };

    // El boot sector de SYSLINUX se compone sobre el BPB recién escrito.
    const auto write_syslinux_vbr = [&]() {
        std::vector<std::uint8_t> bpb(result.layout.sector_size, 0);
        if (bpb.size() != 512) {
            error = "SYSLINUX requiere sectores de 512 B.";
            return false;
        }
        if (!image.read_at(partition_offset, bpb.data(), bpb.size(), error)) {
            return false;
        }
        std::vector<std::uint8_t> merged;
        if (!patch_syslinux_vbr(bpb, request.boot.patch.vbr_code,
                                request.boot.patch.ldlinux_template,
                                ldlinux_first_sector, merged, error)) {
            return false;
        }
        return image.write_at(partition_offset, merged.data(), merged.size(),
                              error);
    };

    const std::vector<std::uint8_t> mbr_code =
        request.boot.patch.syslinux ? request.boot.patch.mbr_code
                                    : std::vector<std::uint8_t>{};

    if (created) {
        if (config.scheme == PartitionScheme::Gpt) {
            const std::vector<std::uint8_t> mbr =
                GptWriter::protective_mbr(result.layout);
            const std::vector<std::uint8_t> primary =
                GptWriter::primary(result.layout, config.format.volume_label);
            const std::vector<std::uint8_t> backup =
                GptWriter::backup(result.layout, config.format.volume_label);
            written =
                !mbr.empty() && !primary.empty() && !backup.empty() &&
                image.write_at(0, mbr.data(), mbr.size(), error) &&
                image.write_at(result.layout.sector_size, primary.data(),
                               primary.size(), error) &&
                write_volume() &&
                image.write_at(
                    result.layout.backup_entries_lba * result.layout.sector_size,
                    backup.data(), backup.size(), error) &&
                image.sync(error);
        } else {
            const std::vector<std::uint8_t> mbr =
                MbrWriter::build(result.layout, mbr_code);
            written =
                mbr.size() == result.layout.sector_size &&
                image.write_at(0, mbr.data(), mbr.size(), error) &&
                write_volume() &&
                (request.boot.patch.syslinux ? write_syslinux_vbr() : true) &&
                image.sync(error);
        }
    }

    std::string close_error;
    const bool closed = image.close(close_error);
    if (!closed && error.empty()) {
        error = close_error;
    }
    if (!created || !written || !closed) {
        std::filesystem::remove(request.output, ignored);
        fail(result, error.empty() ? "No se pudo escribir el medio." : error);
        return result;
    }

    MediaVerifier verifier;
    ImageManifest manifest;
    std::string verify_error;
    if (!verifier.verify(request.output, result.files,
                         config.format.volume_label, manifest, verify_error)) {
        std::filesystem::remove(request.output, ignored);
        fail(result, "El medio recién escrito no verifica: " + verify_error);
        return result;
    }

    if (request.boot.patch.syslinux &&
        !verify_syslinux_install(request.output, partition->first_lba,
                                 mbr_code, request.boot.patch.vbr_code,
                                 request.boot.patch.ldlinux_template,
                                 ldlinux_first_sector, verify_error)) {
        std::filesystem::remove(request.output, ignored);
        fail(result, "El cargador BIOS recién escrito no verifica: " +
                         verify_error);
        return result;
    }

    result.manifest = manifest;
    result.ok = true;
    return result;
}

} // namespace booteable
