#include "fs/FatBuilder.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "core/Bytes.hpp"
#include "core/Sha256.hpp"

namespace booteable {
namespace {

constexpr std::uint32_t kFixedVolumeId = 0x424F4F54u;   // "BOOT"
constexpr std::uint16_t kFixedDate = 0x5C21u;           // 2026-01-01
constexpr std::uint16_t kFixedTime = 0u;
constexpr std::size_t kDirectoryEntryBytes = 32;
constexpr std::size_t kLongNameUnitPerEntry = 13;
constexpr std::uint32_t kFirstDataCluster = 2;
constexpr std::uint64_t kZeroChunkBytes = 1024ull * 1024ull;
constexpr std::uint64_t kCopyChunkBytes = 1024ull * 1024ull;
constexpr std::uint64_t kFatChunkBytes = 64ull * 1024ull;

bool write_at(const FatSink& sink, std::uint64_t offset, const void* data,
              std::size_t length, std::string& error) {
    if (!sink) {
        error = "No hay destino para escribir el volumen FAT.";
        return false;
    }
    if (length == 0) {
        return true;
    }
    return sink(offset, data, length, error);
}

bool report_progress(const FatBuildHooks& hooks, std::uint64_t done,
                     std::uint64_t total) {
    if (!hooks.progress) {
        return true;
    }
    return hooks.progress(done, total);
}

std::uint32_t entry_bytes_for(FileSystemKind fs) {
    return fs == FileSystemKind::Fat16 ? 2u : 4u;
}

std::uint32_t end_of_chain(FileSystemKind fs) {
    return fs == FileSystemKind::Fat16 ? 0xFFFFu : 0x0FFFFFFFu;
}

std::uint32_t reserved_fat_entry(FileSystemKind fs, bool first) {
    if (fs == FileSystemKind::Fat16) {
        return first ? 0xFFF8u : 0xFFFFu;
    }
    return first ? 0x0FFFFFF8u : 0x0FFFFFFFu;
}

std::uint64_t directory_entry_count(const FileTreeNode& node, bool is_root) {
    std::uint64_t entries = is_root ? 1 : 2;   // etiqueta o . / ..
    for (const FileTreeNode& child : node.children) {
        entries += child.name_plan.entries;
    }
    return entries;
}

std::uint64_t directory_cluster_count(const FileTreeNode& node, bool is_root,
                                      const FatVolumeInfo& info) {
    const std::uint64_t entries = directory_entry_count(node, is_root) + 1;
    return (entries * kDirectoryEntryBytes + info.cluster_bytes - 1) /
           info.cluster_bytes;
}

std::vector<std::uint8_t> make_boot_sector(const FatVolumeInfo& info) {
    std::vector<std::uint8_t> sector(info.sector_size, 0);
    sector[0] = 0xEB;
    sector[1] = 0x3C;
    sector[2] = 0x90;
    put_fixed_ascii(sector.data() + 3, 8, "BOOTEABL", 0x20);

    put_le16(sector.data() + 11,
             static_cast<std::uint16_t>(info.sector_size));
    sector[13] = static_cast<std::uint8_t>(info.cluster_sectors);
    put_le16(sector.data() + 14,
             static_cast<std::uint16_t>(info.reserved_sectors));
    sector[16] = static_cast<std::uint8_t>(info.fat_count);
    put_le16(sector.data() + 17,
             static_cast<std::uint16_t>(info.root_entries));
    if (info.total_sectors <= 0xFFFFull) {
        put_le16(sector.data() + 19,
                 static_cast<std::uint16_t>(info.total_sectors));
    } else {
        put_le16(sector.data() + 19, 0);
    }
    sector[21] = 0xF8;   // medio fijo
    if (info.fs == FileSystemKind::Fat16) {
        put_le16(sector.data() + 22,
                 static_cast<std::uint16_t>(info.fat_sectors));
    } else {
        put_le16(sector.data() + 22, 0);
    }
    put_le16(sector.data() + 24, 63);
    put_le16(sector.data() + 26, 255);
    put_le32(sector.data() + 28,
             static_cast<std::uint32_t>(info.hidden_sectors));
    if (info.total_sectors > 0xFFFFull) {
        put_le32(sector.data() + 32,
                 static_cast<std::uint32_t>(info.total_sectors));
    } else {
        put_le32(sector.data() + 32, 0);
    }

    if (info.fs == FileSystemKind::Fat32) {
        put_le32(sector.data() + 36, info.fat_sectors);
        put_le16(sector.data() + 40, 0);   // ExtFlags
        put_le16(sector.data() + 42, 0);   // versión 0.0
        put_le32(sector.data() + 44, info.root_cluster);
        put_le16(sector.data() + 48, 1);   // FSInfo
        put_le16(sector.data() + 50, 6);   // copia del boot sector
        sector[64] = 0x80;                 // drive number
        sector[65] = 0;
        sector[66] = 0x29;                 // firma extendida
        put_le32(sector.data() + 67, kFixedVolumeId);
        put_fixed_ascii(sector.data() + 71, 11, info.volume_label, 0x20);
        put_fixed_ascii(sector.data() + 82, 8, "FAT32", 0x20);
    } else {
        sector[36] = 0x80;                 // drive number
        sector[37] = 0;
        sector[38] = 0x29;                 // firma extendida
        put_le32(sector.data() + 39, kFixedVolumeId);
        put_fixed_ascii(sector.data() + 43, 11, info.volume_label, 0x20);
        put_fixed_ascii(sector.data() + 54, 8, "FAT16", 0x20);
    }

    sector[510] = 0x55;
    sector[511] = 0xAA;
    return sector;
}

std::vector<std::uint8_t> make_fs_info(const FatVolumeInfo& info,
                                       std::uint32_t free_clusters,
                                       std::uint32_t next_free) {
    std::vector<std::uint8_t> sector(info.sector_size, 0);
    put_le32(sector.data() + 0, 0x41615252u);
    put_le32(sector.data() + 484, 0x61417272u);
    put_le32(sector.data() + 488, free_clusters);
    put_le32(sector.data() + 492, next_free);
    put_le32(sector.data() + 508, 0xAA550000u);
    return sector;
}

std::uint8_t lfn_checksum(const std::array<std::uint8_t, 11>& name) {
    std::uint8_t sum = 0;
    for (std::uint8_t value : name) {
        sum = static_cast<std::uint8_t>((sum & 1u) != 0
                                            ? ((sum >> 1) | 0x80u)
                                            : (sum >> 1));
        sum = static_cast<std::uint8_t>(sum + value);
    }
    return sum;
}

void append_lfn_entries(const FatNamePlan& plan,
                        std::vector<std::uint8_t>& out) {
    if (!plan.uses_long_name || plan.long_name.empty()) {
        return;
    }
    const std::uint32_t count = static_cast<std::uint32_t>(
        (plan.long_name.size() + kLongNameUnitPerEntry - 1) /
        kLongNameUnitPerEntry);
    const std::uint8_t checksum = lfn_checksum(plan.short_name);

    for (std::uint32_t sequence = count; sequence > 0; --sequence) {
        std::array<std::uint8_t, kDirectoryEntryBytes> entry{};
        entry[0] = static_cast<std::uint8_t>(
            sequence | (sequence == count ? 0x40u : 0u));
        entry[11] = 0x0F;
        entry[13] = checksum;

        const std::size_t start =
            static_cast<std::size_t>(sequence - 1) * kLongNameUnitPerEntry;
        for (std::size_t index = 0; index < kLongNameUnitPerEntry; ++index) {
            std::uint16_t value = 0xFFFFu;
            const std::size_t position = start + index;
            if (position < plan.long_name.size()) {
                value = static_cast<std::uint16_t>(plan.long_name[position]);
            } else if (position == plan.long_name.size()) {
                value = 0;
            }

            const std::size_t offset =
                index < 5 ? 1 + index * 2
                          : (index < 11 ? 14 + (index - 5) * 2
                                        : 28 + (index - 11) * 2);
            put_le16(entry.data() + offset, value);
        }
        out.insert(out.end(), entry.begin(), entry.end());
    }
}

void append_short_entry(std::vector<std::uint8_t>& out,
                        const std::array<std::uint8_t, 11>& name,
                        std::uint8_t attributes, std::uint8_t nt_reserved,
                        std::uint32_t first_cluster, std::uint32_t size) {
    std::array<std::uint8_t, kDirectoryEntryBytes> entry{};
    std::copy(name.begin(), name.end(), entry.begin());
    entry[11] = attributes;
    entry[12] = nt_reserved;
    entry[13] = 0;
    put_le16(entry.data() + 14, kFixedTime);
    put_le16(entry.data() + 16, kFixedDate);
    put_le16(entry.data() + 18, kFixedDate);
    put_le16(entry.data() + 20,
             static_cast<std::uint16_t>((first_cluster >> 16) & 0xFFFFu));
    put_le16(entry.data() + 22, kFixedTime);
    put_le16(entry.data() + 24, kFixedDate);
    put_le16(entry.data() + 26,
             static_cast<std::uint16_t>(first_cluster & 0xFFFFu));
    put_le32(entry.data() + 28, size);
    out.insert(out.end(), entry.begin(), entry.end());
}

std::array<std::uint8_t, 11> dot_name(const char* text) {
    std::array<std::uint8_t, 11> name{};
    name.fill(static_cast<std::uint8_t>(' '));
    for (std::size_t index = 0; text[index] != '\0' && index < name.size();
         ++index) {
        name[index] = static_cast<std::uint8_t>(text[index]);
    }
    return name;
}

std::array<std::uint8_t, 11> label_name(const std::string& label) {
    std::array<std::uint8_t, 11> name{};
    name.fill(static_cast<std::uint8_t>(' '));
    for (std::size_t index = 0; index < label.size() && index < name.size();
         ++index) {
        name[index] = static_cast<std::uint8_t>(label[index]);
    }
    return name;
}

std::vector<std::uint8_t> make_directory_data(
    const FileTreeNode& node, bool is_root, std::uint32_t parent_cluster,
    const FatVolumeInfo& info, std::string& error) {
    std::uint64_t capacity = 0;
    if (is_root && info.fs == FileSystemKind::Fat16) {
        capacity =
            static_cast<std::uint64_t>(info.root_entries) * kDirectoryEntryBytes;
    } else {
        const std::uint64_t clusters =
            directory_cluster_count(node, is_root, info);
        capacity = clusters * info.cluster_bytes;
    }

    std::vector<std::uint8_t> data(static_cast<std::size_t>(capacity), 0);
    std::size_t offset = 0;
    const auto append = [&data, &offset, &error](
                            const std::vector<std::uint8_t>& bytes) {
        if (offset + bytes.size() > data.size()) {
            error = "El directorio no entra en la geometría FAT.";
            return false;
        }
        std::memcpy(data.data() + offset, bytes.data(), bytes.size());
        offset += bytes.size();
        return true;
    };

    if (is_root) {
        std::vector<std::uint8_t> label;
        append_short_entry(label, label_name(info.volume_label), 0x08, 0, 0, 0);
        if (!append(label)) {
            return {};
        }
    } else {
        std::vector<std::uint8_t> dots;
        append_short_entry(dots, dot_name("."), 0x10, 0, node.first_cluster, 0);
        append_short_entry(dots, dot_name(".."), 0x10, 0, parent_cluster, 0);
        if (!append(dots)) {
            return {};
        }
    }

    for (const FileTreeNode& child : node.children) {
        std::vector<std::uint8_t> entries;
        append_lfn_entries(child.name_plan, entries);
        append_short_entry(entries, child.name_plan.short_name,
                           child.directory ? 0x10 : 0x20,
                           child.name_plan.nt_reserved, child.first_cluster,
                           child.directory
                               ? 0u
                               : static_cast<std::uint32_t>(child.size_bytes));
        if (!append(entries)) {
            return {};
        }
    }

    return data;
}

bool write_directory(const FileTreeNode& node, bool is_root,
                     std::uint32_t parent_cluster, const FatVolumeInfo& info,
                     const FatSink& sink, std::string& error) {
    const std::vector<std::uint8_t> data =
        make_directory_data(node, is_root, parent_cluster, info, error);
    if (data.empty() && !error.empty()) {
        return false;
    }

    if (is_root && info.fs == FileSystemKind::Fat16) {
        if (!write_at(sink, info.root_offset, data.data(), data.size(),
                      error)) {
            return false;
        }
    } else {
        const std::uint64_t clusters =
            data.size() / info.cluster_bytes;
        for (std::uint64_t index = 0; index < clusters; ++index) {
            const std::uint64_t offset =
                info.data_offset +
                (static_cast<std::uint64_t>(node.first_cluster) -
                 kFirstDataCluster + index) *
                    info.cluster_bytes;
            if (!write_at(sink, offset,
                          data.data() + index * info.cluster_bytes,
                          info.cluster_bytes, error)) {
                return false;
            }
        }
    }

    for (const FileTreeNode& child : node.children) {
        if (child.directory &&
            !write_directory(child, false, is_root ? 0 : node.first_cluster,
                             info, sink, error)) {
            return false;
        }
    }
    return true;
}

struct ClusterRun {
    std::uint32_t first = 0;
    std::uint32_t count = 0;
};

bool collect_runs(const FileTreeNode& node, bool is_root,
                  const FatVolumeInfo& info, std::vector<ClusterRun>& runs,
                  std::string& error) {
    if (!(is_root && info.fs == FileSystemKind::Fat16)) {
        const std::uint64_t clusters =
            directory_cluster_count(node, is_root, info);
        if (clusters > 0xFFFFFFFFull) {
            error = "El directorio es demasiado grande para FAT.";
            return false;
        }
        runs.push_back(ClusterRun{node.first_cluster,
                                  static_cast<std::uint32_t>(clusters)});
    }

    for (const FileTreeNode& child : node.children) {
        if (child.directory) {
            if (!collect_runs(child, false, info, runs, error)) {
                return false;
            }
            continue;
        }
        if (child.size_bytes == 0) {
            continue;
        }
        const std::uint64_t clusters =
            (child.size_bytes + info.cluster_bytes - 1) / info.cluster_bytes;
        if (clusters > 0xFFFFFFFFull) {
            error = "El archivo '" + child.path + "' es demasiado grande.";
            return false;
        }
        runs.push_back(
            ClusterRun{child.first_cluster, static_cast<std::uint32_t>(clusters)});
    }
    return true;
}

bool validate_runs(const std::vector<ClusterRun>& runs,
                   const FatVolumeInfo& info, std::string& error) {
    std::uint64_t total = 0;
    std::uint64_t previous_end = 0;
    for (const ClusterRun& run : runs) {
        if (run.count == 0 || run.first < kFirstDataCluster) {
            error = "La asignación de clústeres es inválida.";
            return false;
        }
        const std::uint64_t end =
            static_cast<std::uint64_t>(run.first) + run.count;
        if (end > static_cast<std::uint64_t>(info.cluster_count) +
                      kFirstDataCluster) {
            error = "La asignación de clústeres se sale del volumen.";
            return false;
        }
        if (previous_end != 0 && run.first < previous_end) {
            error = "La asignación de clústeres se solapa.";
            return false;
        }
        previous_end = end;
        total += run.count;
    }
    if (total != info.used_clusters) {
        error = "La asignación de clústeres no coincide con el plan.";
        return false;
    }
    return true;
}

bool write_fat(const FatVolumeInfo& info, std::vector<ClusterRun> runs,
               const FatSink& sink, std::string& error) {
    std::sort(runs.begin(), runs.end(),
              [](const ClusterRun& left, const ClusterRun& right) {
                  return left.first < right.first;
              });
    if (!validate_runs(runs, info, error)) {
        return false;
    }

    const std::uint32_t entry_bytes = entry_bytes_for(info.fs);
    const std::uint32_t eoc = end_of_chain(info.fs);
    const std::uint64_t fat_bytes =
        static_cast<std::uint64_t>(info.fat_sectors) * info.sector_size;
    const std::uint64_t total_entries = fat_bytes / entry_bytes;
    const std::uint64_t chunk_entries =
        std::max<std::uint64_t>(1, kFatChunkBytes / entry_bytes);

    std::size_t run_index = 0;
    std::vector<std::uint8_t> buffer;
    for (std::uint64_t start = 0; start < total_entries;
         start += chunk_entries) {
        const std::uint64_t count =
            std::min(chunk_entries, total_entries - start);
        buffer.assign(static_cast<std::size_t>(count * entry_bytes), 0);

        for (std::uint64_t index = 0; index < count; ++index) {
            const std::uint64_t cluster = start + index;
            if (cluster > static_cast<std::uint64_t>(info.cluster_count) + 1) {
                break;
            }
            std::uint32_t value = 0;
            if (cluster == 0) {
                value = reserved_fat_entry(info.fs, true);
            } else if (cluster == 1) {
                value = reserved_fat_entry(info.fs, false);
            } else {
                while (run_index < runs.size() &&
                       static_cast<std::uint64_t>(runs[run_index].first) +
                               runs[run_index].count <=
                           cluster) {
                    ++run_index;
                }
                if (run_index < runs.size() &&
                    runs[run_index].first <= cluster) {
                    const std::uint32_t position =
                        static_cast<std::uint32_t>(cluster) -
                        runs[run_index].first;
                    value = position + 1 < runs[run_index].count
                                ? static_cast<std::uint32_t>(cluster + 1)
                                : eoc;
                }
            }

            if (entry_bytes == 2) {
                put_le16(buffer.data() + index * 2,
                         static_cast<std::uint16_t>(value));
            } else {
                put_le32(buffer.data() + index * 4, value & 0x0FFFFFFFu);
            }
        }

        const std::uint64_t offset = start * entry_bytes;
        if (!write_at(sink, info.fat_offset + offset, buffer.data(),
                      buffer.size(), error) ||
            !write_at(sink, info.fat2_offset + offset, buffer.data(),
                      buffer.size(), error)) {
            return false;
        }
    }
    return true;
}

std::uint64_t sum_file_bytes(const FileTreeNode& node) {
    std::uint64_t total = 0;
    for (const FileTreeNode& child : node.children) {
        if (child.directory) {
            total += sum_file_bytes(child);
        } else {
            total += child.size_bytes;
        }
    }
    return total;
}

bool write_files(const FileTreeNode& node, const FatSourceReader& source,
                 const FatSink& sink, const FatVolumeInfo& info,
                 const FatBuildHooks& hooks, std::uint64_t& done,
                 std::uint64_t total, bool& cancelled, std::string& error) {
    for (const FileTreeNode& child : node.children) {
        if (child.directory) {
            if (!write_files(child, source, sink, info, hooks, done, total,
                             cancelled, error)) {
                return false;
            }
            continue;
        }
        if (child.size_bytes == 0) {
            continue;
        }
        if (!source) {
            error = "Falta el lector de la imagen para '" + child.path + "'.";
            return false;
        }

        Sha256 hash;
        const std::uint64_t file_offset =
            info.data_offset +
            (static_cast<std::uint64_t>(child.first_cluster) -
             kFirstDataCluster) *
                info.cluster_bytes;
        std::vector<std::uint8_t> buffer(
            static_cast<std::size_t>(
                std::min(kCopyChunkBytes, child.size_bytes)));
        std::uint64_t position = 0;
        while (position < child.size_bytes) {
            const std::size_t take = static_cast<std::size_t>(
                std::min<std::uint64_t>(buffer.size(),
                                        child.size_bytes - position));
            std::string read_error;
            if (!source(child, position, buffer.data(), take, read_error)) {
                error = read_error.empty()
                            ? "No se pudo leer '" + child.path + "'."
                            : read_error;
                return false;
            }
            hash.update(buffer.data(), take);
            if (!write_at(sink, file_offset + position, buffer.data(), take,
                          error)) {
                return false;
            }
            position += take;
            done += take;
            if (!report_progress(hooks, done, total)) {
                cancelled = true;
                error = "Operación cancelada.";
                return false;
            }
        }

        if (!child.sha256.empty()) {
            const std::string actual = hash.finish_hex();
            if (actual != child.sha256) {
                error = "El SHA-256 de '" + child.path +
                        "' no coincide con la imagen.";
                return false;
            }
        }

        const std::uint64_t remainder =
            child.size_bytes % info.cluster_bytes;
        if (remainder != 0) {
            const std::uint64_t padding = info.cluster_bytes - remainder;
            std::vector<std::uint8_t> zeros(
                static_cast<std::size_t>(padding), 0);
            if (!write_at(sink, file_offset + child.size_bytes, zeros.data(),
                          zeros.size(), error)) {
                return false;
            }
        }
    }
    return true;
}

bool zero_data_region(const FatVolumeInfo& info, const FatSink& sink,
                      const FatBuildHooks& hooks, std::uint64_t& done,
                      std::uint64_t total, bool& cancelled,
                      std::string& error) {
    const std::uint64_t region =
        static_cast<std::uint64_t>(info.cluster_count) * info.cluster_bytes;
    const std::size_t chunk = static_cast<std::size_t>(
        std::min<std::uint64_t>(kZeroChunkBytes, region == 0 ? 1 : region));
    std::vector<std::uint8_t> zeros(chunk, 0);

    std::uint64_t position = 0;
    while (position < region) {
        const std::size_t take = static_cast<std::size_t>(
            std::min<std::uint64_t>(zeros.size(), region - position));
        if (!write_at(sink, info.data_offset + position, zeros.data(), take,
                      error)) {
            return false;
        }
        position += take;
        done += take;
        if (!report_progress(hooks, done, total)) {
            cancelled = true;
            error = "Operación cancelada.";
            return false;
        }
    }
    return true;
}

} // namespace

bool build_fat_volume(const FatVolumeSpec& spec, const FileTree& tree,
                      const FatSourceReader& source, const FatSink& sink,
                      const FatBuildHooks& hooks, FatBuildResult& result) {
    result = FatBuildResult{};
    if (!sink) {
        result.error = "No hay destino para escribir el volumen FAT.";
        return false;
    }
    if (!plan_fat_volume(spec, tree, result.plan, result.error)) {
        return false;
    }

    const FatVolumeInfo& info = result.plan.info;
    const std::uint64_t file_bytes = sum_file_bytes(result.plan.tree.root);
    const std::uint64_t data_region =
        static_cast<std::uint64_t>(info.cluster_count) * info.cluster_bytes;
    const std::uint64_t total =
        spec.quick ? file_bytes : data_region + file_bytes;
    std::uint64_t done = 0;
    bool cancelled = false;

    const std::vector<std::uint8_t> boot = make_boot_sector(info);
    if (!write_at(sink, 0, boot.data(), boot.size(), result.error)) {
        return false;
    }
    if (info.fs == FileSystemKind::Fat32) {
        const std::vector<std::uint8_t> fsinfo =
            make_fs_info(info, result.plan.free_clusters,
                         result.plan.next_free_cluster);
        if (!write_at(sink, info.sector_size, fsinfo.data(), fsinfo.size(),
                      result.error) ||
            !write_at(sink, 6ull * info.sector_size, boot.data(),
                      boot.size(), result.error) ||
            !write_at(sink, 7ull * info.sector_size, fsinfo.data(),
                      fsinfo.size(), result.error)) {
            return false;
        }
    }

    std::vector<ClusterRun> runs;
    if (!collect_runs(result.plan.tree.root, true, info, runs, result.error)) {
        return false;
    }
    if (!write_fat(info, runs, sink, result.error)) {
        return false;
    }

    if (!spec.quick) {
        if (!zero_data_region(info, sink, hooks, done, total, cancelled,
                              result.error)) {
            result.cancelled = cancelled;
            return false;
        }
    }

    if (!write_directory(result.plan.tree.root, true, 0, info, sink,
                         result.error)) {
        return false;
    }
    if (!write_files(result.plan.tree.root, source, sink, info, hooks, done,
                     total, cancelled, result.error)) {
        result.cancelled = cancelled;
        return false;
    }

    result.ok = true;
    return true;
}

} // namespace booteable
