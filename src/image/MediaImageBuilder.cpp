#include "image/MediaImageBuilder.hpp"

#include <algorithm>
#include <fstream>
#include <memory>
#include <system_error>
#include <vector>

#include "core/Sha256.hpp"
#include "fs/FatBuilder.hpp"
#include "image/ImageFile.hpp"
#include "image/MediaVerifier.hpp"
#include "partition/GptWriter.hpp"
#include "partition/MbrWriter.hpp"

namespace booteable {
namespace {

constexpr std::size_t kHashChunk = 1024 * 1024;

struct SourceHandle {
    std::ifstream stream;
    std::uint64_t base_offset = 0;
};

void fail(MediaBuildResult& result, const std::string& message) {
    result.ok = false;
    result.error = message;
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

    const FatVolumePlan fat = plan_fat_volume(
        FatVolumeSpec{config.fs,
                      partition->bytes(result.layout.sector_size),
                      result.layout.sector_size,
                      config.format.cluster_bytes,
                      512,
                      partition->first_lba});
    result.fat = fat;
    if (!fat.ok) {
        fail(result, fat.error.empty() ? "No se pudo planificar el volumen FAT."
                                       : fat.error);
        return result;
    }

    std::vector<std::unique_ptr<SourceHandle>> handles;
    std::vector<FatInputFile> fat_files;
    handles.reserve(request.files.size());
    fat_files.reserve(request.files.size());
    result.files.reserve(request.files.size());

    for (const MediaSourceFile& source : request.files) {
        std::error_code file_error;
        const std::uint64_t file_bytes =
            std::filesystem::file_size(source.source_path, file_error);
        if (file_error) {
            fail(result, "No se pudo medir '" + source.source_path.string() +
                             "': " + file_error.message());
            return result;
        }
        if (source.source_offset > file_bytes) {
            fail(result, "El offset de '" + source.path + "' está fuera del archivo.");
            return result;
        }
        const std::uint64_t available = file_bytes - source.source_offset;
        const std::uint64_t size =
            source.size_bytes == 0 ? available
                                   : std::min(source.size_bytes, available);
        if (source.size_bytes != 0 && source.size_bytes > available) {
            fail(result, "El archivo '" + source.path + "' no tiene los bytes pedidos.");
            return result;
        }
        if (size > kFatMaxFileBytes) {
            fail(result, "El archivo '" + source.path +
                             "' supera el límite de 4 GiB − 1.");
            return result;
        }

        std::string sha;
        std::string sha_error;
        if (!compute_source_sha(source.source_path, source.source_offset, size,
                                sha, sha_error)) {
            fail(result, sha_error);
            return result;
        }

        auto handle = std::make_unique<SourceHandle>();
        handle->base_offset = source.source_offset;
        handle->stream.open(source.source_path, std::ios::binary);
        if (!handle->stream) {
            fail(result, "No se pudo abrir '" + source.source_path.string() + "'.");
            return result;
        }

        SourceHandle* raw = handle.get();
        FatInputFile fat_file;
        fat_file.path = source.path;
        fat_file.size_bytes = size;
        fat_file.read = [raw](std::uint64_t offset, void* data,
                              std::size_t length, std::string& read_error) {
            raw->stream.clear();
            raw->stream.seekg(
                static_cast<std::streamoff>(raw->base_offset + offset),
                std::ios::beg);
            if (!raw->stream) {
                read_error = "No se pudo posicionar el archivo de origen.";
                return false;
            }
            raw->stream.read(static_cast<char*>(data),
                             static_cast<std::streamsize>(length));
            if (raw->stream.gcount() != static_cast<std::streamsize>(length)) {
                read_error = "La lectura del archivo de origen quedó incompleta.";
                return false;
            }
            return true;
        };
        fat_files.push_back(fat_file);
        result.files.push_back(
            MediaFile{source.path, size, source.source_offset, sha});
        handles.push_back(std::move(handle));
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
    const FatWriteSink sink = [&image, partition_offset](
                                  std::uint64_t offset, const void* data,
                                  std::size_t length, std::string& sink_error) {
        return image.write_at(partition_offset + offset, data, length,
                              sink_error);
    };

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
                write_fat_volume(fat, config.format.volume_label, fat_files,
                                 sink, error) &&
                image.write_at(
                    result.layout.backup_entries_lba * result.layout.sector_size,
                    backup.data(), backup.size(), error) &&
                image.sync(error);
        } else {
            const std::vector<std::uint8_t> mbr = MbrWriter::build(result.layout);
            written =
                mbr.size() == result.layout.sector_size &&
                image.write_at(0, mbr.data(), mbr.size(), error) &&
                write_fat_volume(fat, config.format.volume_label, fat_files,
                                 sink, error) &&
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

    result.manifest = manifest;
    result.ok = true;
    return result;
}

} // namespace booteable
