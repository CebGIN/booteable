#include "fs/FsVerifier.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <map>
#include <string>
#include <vector>

#include "core/Bytes.hpp"
#include "core/Sha256.hpp"
#include "domain/Validation.hpp"

namespace booteable {
namespace {

constexpr std::size_t kDirectoryEntryBytes = 32;
constexpr std::uint32_t kFirstDataCluster = 2;
constexpr std::uint32_t kFat16MinimumClusters = 4085;
constexpr std::uint32_t kFat16MaximumClusters = 65524;
constexpr std::uint32_t kFat32MinimumClusters = 65525;
constexpr std::uint32_t kFat32MaximumClusters = 0x0FFFFFF5u;
constexpr std::uint64_t kCompareChunk = 1024ull * 1024ull;

bool fail(std::string& error, const std::string& message) {
    if (error.empty()) {
        error = message;
    }
    return false;
}

std::string trim_spaces(const std::string& text) {
    std::size_t end = text.size();
    while (end > 0 && text[end - 1] == ' ') {
        --end;
    }
    return text.substr(0, end);
}

std::uint32_t end_of_chain(FileSystemKind fs) {
    return fs == FileSystemKind::Fat16 ? 0xFFFFu : 0x0FFFFFFFu;
}

std::uint32_t entry_bytes_for(FileSystemKind fs) {
    return fs == FileSystemKind::Fat16 ? 2u : 4u;
}

std::uint64_t directory_entry_count(const FileTreeNode& node, bool is_root) {
    std::uint64_t entries = is_root ? 1 : 2;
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

bool read_at(const FatReader& reader, std::uint64_t offset, void* data,
             std::size_t length, std::string& error,
             const std::string& context) {
    if (!reader) {
        return fail(error, "No hay lector para verificar el volumen FAT.");
    }
    std::string read_error;
    if (!reader(offset, data, length, read_error)) {
        error = context + ": " + read_error;
        return false;
    }
    return true;
}

bool parse_boot_sector(const std::vector<std::uint8_t>& boot,
                       FatVolumeInfo& info, std::string& error) {
    if (boot.size() < 512) {
        return fail(error, "El sector de arranque FAT es demasiado corto.");
    }
    if (boot[510] != 0x55 || boot[511] != 0xAA) {
        return fail(error, "La firma del sector de arranque FAT no es 0x55AA.");
    }
    const std::uint16_t sector_size = read_le16(boot.data() + 11);
    if (!is_supported_sector(sector_size)) {
        return fail(error, "El BPB declara un sector lógico no soportado.");
    }
    if (boot.size() < sector_size) {
        return fail(error, "El BPB no entra en el sector leído.");
    }

    const std::uint8_t cluster_sectors = boot[13];
    if (cluster_sectors == 0) {
        return fail(error, "El BPB declara cero sectores por clúster.");
    }
    const std::uint32_t cluster_bytes =
        static_cast<std::uint32_t>(cluster_sectors) * sector_size;
    if (!is_supported_cluster_size(cluster_bytes) ||
        cluster_bytes < sector_size) {
        return fail(error, "El BPB declara un clúster no soportado.");
    }

    const std::uint16_t reserved = read_le16(boot.data() + 14);
    const std::uint8_t fat_count = boot[16];
    const std::uint16_t root_entries = read_le16(boot.data() + 17);
    const std::uint16_t total16 = read_le16(boot.data() + 19);
    const std::uint8_t media = boot[21];
    const std::uint16_t fat16 = read_le16(boot.data() + 22);
    const std::uint32_t total32 = read_le32(boot.data() + 32);
    const std::uint32_t fat32 = read_le32(boot.data() + 36);
    const std::uint32_t hidden = read_le32(boot.data() + 28);

    if (reserved == 0 || fat_count == 0) {
        return fail(error, "El BPB declara reservados o FAT inválidos.");
    }
    if (media != 0xF8) {
        return fail(error, "El BPB no usa el descriptor de medio esperado.");
    }
    if (total16 != 0 && total32 != 0) {
        return fail(error, "El BPB declara dos tamaños de volumen a la vez.");
    }
    const std::uint64_t total_sectors =
        total16 != 0 ? static_cast<std::uint64_t>(total16)
                     : static_cast<std::uint64_t>(total32);
    if (total_sectors == 0) {
        return fail(error, "El BPB no declara el tamaño del volumen.");
    }
    if (total_sectors > 0xFFFFFFFFull) {
        return fail(error, "El BPB declara un volumen demasiado grande.");
    }

    FileSystemKind fs = FileSystemKind::Fat16;
    std::uint64_t fat_sectors = 0;
    if (root_entries == 0 && fat16 == 0) {
        if (fat32 == 0) {
            return fail(error, "El BPB no declara el tamaño de la FAT.");
        }
        fs = FileSystemKind::Fat32;
        fat_sectors = fat32;
    } else if (root_entries != 0 && fat16 != 0) {
        // En FAT16, el offset 36 pertenece al bloque extendido, no a FATSz32.
        fs = FileSystemKind::Fat16;
        fat_sectors = fat16;
    } else {
        return fail(error, "El BPB mezcla campos de FAT16 y FAT32.");
    }

    const std::string fs_type = trim_spaces(std::string(
        reinterpret_cast<const char*>(boot.data() +
                                      (fs == FileSystemKind::Fat16 ? 54 : 82)),
        8));
    if (fs_type != (fs == FileSystemKind::Fat16 ? "FAT16" : "FAT32")) {
        return fail(error, "La etiqueta de tipo de FAT no coincide con el BPB.");
    }

    const std::uint64_t root_dir_sectors =
        fs == FileSystemKind::Fat16
            ? (static_cast<std::uint64_t>(root_entries) *
                       kDirectoryEntryBytes +
               sector_size - 1) /
                  sector_size
            : 0;
    const std::uint64_t first_data_sector =
        static_cast<std::uint64_t>(reserved) +
        static_cast<std::uint64_t>(fat_count) * fat_sectors +
        root_dir_sectors;
    if (first_data_sector >= total_sectors) {
        return fail(error, "La primera región de datos queda fuera del volumen.");
    }
    const std::uint64_t clusters =
        (total_sectors - first_data_sector) / cluster_sectors;
    if (fs == FileSystemKind::Fat16) {
        if (clusters < kFat16MinimumClusters ||
            clusters > kFat16MaximumClusters) {
            return fail(error, "La cantidad de clústeres no entra en FAT16.");
        }
    } else if (clusters < kFat32MinimumClusters ||
               clusters > kFat32MaximumClusters) {
        return fail(error, "La cantidad de clústeres no entra en FAT32.");
    }

    const std::uint32_t root_cluster =
        fs == FileSystemKind::Fat32 ? read_le32(boot.data() + 44) : 0;
    if (fs == FileSystemKind::Fat32 &&
        (root_cluster < kFirstDataCluster ||
         root_cluster > clusters + kFirstDataCluster - 1)) {
        return fail(error, "El clúster raíz de FAT32 está fuera del volumen.");
    }

    info = FatVolumeInfo{};
    info.fs = fs;
    info.sector_size = sector_size;
    info.cluster_bytes = cluster_bytes;
    info.cluster_sectors = cluster_sectors;
    info.reserved_sectors = reserved;
    info.fat_count = fat_count;
    info.fat_sectors = static_cast<std::uint32_t>(fat_sectors);
    info.root_entries = root_entries;
    info.total_sectors = total_sectors;
    info.cluster_count = static_cast<std::uint32_t>(clusters);
    info.root_cluster = root_cluster;
    info.root_dir_sectors = root_dir_sectors;
    info.first_data_sector = first_data_sector;
    info.fat_offset = static_cast<std::uint64_t>(reserved) * sector_size;
    info.fat2_offset =
        info.fat_offset + fat_sectors * static_cast<std::uint64_t>(sector_size);
    info.data_offset = first_data_sector * sector_size;
    info.root_offset =
        fs == FileSystemKind::Fat16
            ? info.fat2_offset +
                  fat_sectors * static_cast<std::uint64_t>(sector_size)
            : info.data_offset;
    info.volume_bytes = total_sectors * sector_size;
    info.hidden_sectors = hidden;
    info.volume_label = trim_spaces(std::string(
        reinterpret_cast<const char*>(boot.data() +
                                      (fs == FileSystemKind::Fat16 ? 43 : 71)),
        11));
    info.uses_fsinfo = fs == FileSystemKind::Fat32;
    return true;
}

bool compare_geometry(const FatVolumeInfo& parsed,
                      const FatVolumeInfo& expected, std::string& error) {
    const auto mismatch = [&error](const char* field) {
        error = std::string("La geometría del volumen no coincide en ") + field +
                ".";
        return false;
    };
    if (parsed.fs != expected.fs) {
        return mismatch("el tipo de FAT");
    }
    if (parsed.sector_size != expected.sector_size) {
        return mismatch("el sector lógico");
    }
    if (parsed.cluster_bytes != expected.cluster_bytes) {
        return mismatch("el tamaño de clúster");
    }
    if (parsed.cluster_sectors != expected.cluster_sectors) {
        return mismatch("los sectores por clúster");
    }
    if (parsed.reserved_sectors != expected.reserved_sectors) {
        return mismatch("los sectores reservados");
    }
    if (parsed.fat_count != expected.fat_count) {
        return mismatch("la cantidad de FAT");
    }
    if (parsed.fat_sectors != expected.fat_sectors) {
        return mismatch("el tamaño de la FAT");
    }
    if (parsed.root_entries != expected.root_entries) {
        return mismatch("las entradas de la raíz");
    }
    if (parsed.total_sectors != expected.total_sectors) {
        return mismatch("el total de sectores");
    }
    if (parsed.cluster_count != expected.cluster_count) {
        return mismatch("la cantidad de clústeres");
    }
    if (parsed.root_cluster != expected.root_cluster) {
        return mismatch("el clúster raíz");
    }
    if (parsed.first_data_sector != expected.first_data_sector) {
        return mismatch("el inicio de los datos");
    }
    if (parsed.hidden_sectors != expected.hidden_sectors) {
        return mismatch("los sectores ocultos");
    }
    if (parsed.volume_bytes != expected.volume_bytes) {
        return mismatch("el tamaño del volumen");
    }
    if (parsed.volume_label != expected.volume_label) {
        return mismatch("la etiqueta del volumen");
    }
    return true;
}

class FatTableView {
public:
    FatTableView(const FatReader& reader, const FatVolumeInfo& info)
        : reader_(reader), info_(info), fat_offset_(info.fat_offset) {}

    bool entry(std::uint32_t cluster, std::uint32_t& value,
               std::string& error) {
        if (cluster >= info_.cluster_count + kFirstDataCluster) {
            return fail(error, "La cadena FAT apunta fuera del volumen.");
        }
        const std::uint32_t entry_bytes = entry_bytes_for(info_.fs);
        const std::uint64_t byte_offset =
            static_cast<std::uint64_t>(cluster) * entry_bytes;
        const std::uint64_t sector_index = byte_offset / info_.sector_size;
        const std::size_t within =
            static_cast<std::size_t>(byte_offset % info_.sector_size);
        if (!cache_valid_ || cache_sector_ != sector_index) {
            cache_.assign(info_.sector_size, 0);
            if (!read_at(reader_, fat_offset_ + sector_index * info_.sector_size,
                         cache_.data(), cache_.size(), error, "FAT")) {
                return false;
            }
            cache_sector_ = sector_index;
            cache_valid_ = true;
        }
        if (within + entry_bytes > cache_.size()) {
            return fail(error, "La entrada FAT no entra en el sector leído.");
        }
        if (entry_bytes == 2) {
            value = read_le16(cache_.data() + within);
        } else {
            value = read_le32(cache_.data() + within) & 0x0FFFFFFFu;
        }
        return true;
    }

private:
    const FatReader& reader_;
    const FatVolumeInfo& info_;
    std::uint64_t fat_offset_;
    std::uint64_t cache_sector_ = 0;
    bool cache_valid_ = false;
    std::vector<std::uint8_t> cache_;
};

bool compare_fat_copies(const FatReader& reader, const FatVolumeInfo& info,
                        std::string& error) {
    const std::uint64_t fat_bytes =
        static_cast<std::uint64_t>(info.fat_sectors) * info.sector_size;
    std::vector<std::uint8_t> first(
        static_cast<std::size_t>(std::min(kCompareChunk, fat_bytes)));
    std::vector<std::uint8_t> second(first.size());
    std::uint64_t offset = 0;
    while (offset < fat_bytes) {
        const std::size_t take = static_cast<std::size_t>(
            std::min<std::uint64_t>(first.size(), fat_bytes - offset));
        if (!read_at(reader, info.fat_offset + offset, first.data(), take,
                     error, "FAT primaria") ||
            !read_at(reader, info.fat2_offset + offset, second.data(), take,
                     error, "FAT de respaldo")) {
            return false;
        }
        if (std::memcmp(first.data(), second.data(), take) != 0) {
            return fail(error, "Las dos copias de la FAT no coinciden.");
        }
        offset += take;
    }
    return true;
}

struct VerifyRun {
    std::uint32_t first = 0;
    std::uint32_t count = 0;
    std::string label;
};

bool collect_runs(const FileTreeNode& node, bool is_root,
                  const FatVolumeInfo& info, std::vector<VerifyRun>& runs,
                  std::string& error) {
    if (!(is_root && info.fs == FileSystemKind::Fat16)) {
        const std::uint64_t clusters =
            directory_cluster_count(node, is_root, info);
        if (clusters > 0xFFFFFFFFull) {
            return fail(error, "Un directorio no entra en FAT.");
        }
        runs.push_back(VerifyRun{node.first_cluster,
                                 static_cast<std::uint32_t>(clusters),
                                 "directorio '" + node.path + "'"});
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
            return fail(error, "Un archivo no entra en FAT.");
        }
        runs.push_back(VerifyRun{child.first_cluster,
                                 static_cast<std::uint32_t>(clusters),
                                 "archivo '" + child.path + "'"});
    }
    return true;
}

bool validate_chain(FatTableView& fat, const VerifyRun& run,
                    const FatVolumeInfo& info, std::string& error) {
    std::uint32_t cluster = run.first;
    for (std::uint32_t index = 0; index < run.count; ++index) {
        if (cluster < kFirstDataCluster ||
            cluster >= info.cluster_count + kFirstDataCluster) {
            return fail(error, "La cadena de " + run.label +
                                   " apunta fuera del volumen.");
        }
        std::uint32_t value = 0;
        if (!fat.entry(cluster, value, error)) {
            return false;
        }
        if (index + 1 == run.count) {
            if (value != end_of_chain(info.fs)) {
                return fail(error, "La cadena de " + run.label +
                                       " no termina donde debería.");
            }
        } else {
            if (value == end_of_chain(info.fs)) {
                return fail(error, "La cadena de " + run.label +
                                       " termina antes de tiempo.");
            }
            cluster = value;
        }
    }
    return true;
}

bool verify_allocation(FatTableView& fat, const std::vector<VerifyRun>& runs,
                       const FatVolumeInfo& info,
                       const FatVolumePlan& expected_plan,
                       std::string& error) {
    std::uint64_t total = 0;
    std::uint64_t previous_end = 0;
    for (const VerifyRun& run : runs) {
        if (run.count == 0 || run.first < kFirstDataCluster) {
            return fail(error, "La asignación de clústeres es inválida.");
        }
        const std::uint64_t end =
            static_cast<std::uint64_t>(run.first) + run.count;
        if (end > static_cast<std::uint64_t>(info.cluster_count) +
                      kFirstDataCluster) {
            return fail(error, "La asignación de clústeres se sale del volumen.");
        }
        if (previous_end != 0 && run.first < previous_end) {
            return fail(error, "La asignación de clústeres se solapa.");
        }
        previous_end = end;
        total += run.count;
        if (!validate_chain(fat, run, info, error)) {
            return false;
        }
    }
    if (total != expected_plan.info.used_clusters) {
        return fail(error, "La asignación de clústeres no coincide con el plan.");
    }

    const std::uint32_t bad_cluster =
        info.fs == FileSystemKind::Fat16 ? 0xFFF7u : 0x0FFFFFF7u;
    std::uint64_t allocated = 0;
    for (std::uint32_t cluster = kFirstDataCluster;
         cluster < info.cluster_count + kFirstDataCluster; ++cluster) {
        std::uint32_t value = 0;
        if (!fat.entry(cluster, value, error)) {
            return false;
        }
        if (value == 0) {
            continue;
        }
        if (value == bad_cluster) {
            return fail(error, "La FAT contiene un clúster marcado como dañado.");
        }
        if (value != end_of_chain(info.fs) &&
            (value < kFirstDataCluster ||
             value >= info.cluster_count + kFirstDataCluster)) {
            return fail(error, "La FAT apunta fuera del volumen.");
        }
        ++allocated;
    }
    if (allocated != expected_plan.info.used_clusters) {
        return fail(error,
                    "La FAT tiene clústeres asignados que no están en el plan.");
    }
    return true;
}

struct ParsedDirectoryEntry {
    std::string short_name;   // 11 bytes
    std::uint8_t nt_reserved = 0;
    std::u16string long_name;
    bool has_long_name = false;
    std::uint8_t attributes = 0;
    std::uint32_t first_cluster = 0;
    std::uint32_t size = 0;
};

std::uint8_t lfn_checksum(const std::string& name) {
    std::uint8_t sum = 0;
    for (std::size_t index = 0; index < 11; ++index) {
        const std::uint8_t value =
            index < name.size() ? static_cast<std::uint8_t>(name[index])
                                : static_cast<std::uint8_t>(' ');
        sum = static_cast<std::uint8_t>((sum & 1u) != 0
                                            ? ((sum >> 1) | 0x80u)
                                            : (sum >> 1));
        sum = static_cast<std::uint8_t>(sum + value);
    }
    return sum;
}

std::string display_short_name(const ParsedDirectoryEntry& entry) {
    std::string base = entry.short_name.substr(0, 8);
    std::string ext = entry.short_name.substr(8, 3);
    const bool lower_base = (entry.nt_reserved & 0x08u) != 0;
    const bool lower_ext = (entry.nt_reserved & 0x10u) != 0;
    for (char& character : base) {
        if (lower_base && character >= 'A' && character <= 'Z') {
            character = static_cast<char>(character - 'A' + 'a');
        }
    }
    for (char& character : ext) {
        if (lower_ext && character >= 'A' && character <= 'Z') {
            character = static_cast<char>(character - 'A' + 'a');
        }
    }
    base = trim_spaces(base);
    ext = trim_spaces(ext);
    return ext.empty() ? base : base + "." + ext;
}

bool parse_directory_bytes(const std::vector<std::uint8_t>& data,
                           std::vector<ParsedDirectoryEntry>& entries,
                           std::string& error) {
    entries.clear();
    std::map<std::uint32_t, std::u16string> lfn_parts;
    std::uint32_t lfn_last = 0;
    std::uint8_t lfn_sum = 0;
    bool in_lfn = false;

    for (std::size_t offset = 0; offset + kDirectoryEntryBytes <= data.size();
         offset += kDirectoryEntryBytes) {
        const std::uint8_t* raw = data.data() + offset;
        if (raw[0] == 0x00) {
            for (std::size_t index = offset; index < data.size(); ++index) {
                if (data[index] != 0) {
                    return fail(error,
                                "Hay datos después del final de un directorio.");
                }
            }
            return true;
        }
        if (raw[0] == 0xE5) {
            return fail(error, "Un directorio contiene una entrada borrada.");
        }

        const std::uint8_t attributes = raw[11];
        if ((attributes & 0x3Fu) == 0x0Fu) {
            const std::uint32_t sequence = raw[0] & 0x1Fu;
            if (sequence == 0) {
                return fail(error, "Una entrada LFN tiene secuencia cero.");
            }
            if ((raw[0] & 0x40u) != 0) {
                lfn_last = sequence;
            }
            if (in_lfn && lfn_sum != raw[13]) {
                return fail(error,
                            "Las entradas LFN tienen checksums distintos.");
            }
            lfn_sum = raw[13];
            std::u16string part;
            part.reserve(13);
            const std::size_t offsets[13] = {1,  3,  5,  7,  9,  14, 16,
                                             18, 20, 22, 24, 28, 30};
            for (std::size_t index = 0; index < 13; ++index) {
                part.push_back(
                    static_cast<char16_t>(read_le16(raw + offsets[index])));
            }
            lfn_parts[sequence] = part;
            in_lfn = true;
            continue;
        }

        if ((attributes & 0x08u) == 0 && (attributes & 0x10u) == 0 &&
            (attributes & 0x20u) == 0) {
            return fail(error, "Una entrada FAT tiene atributos desconocidos.");
        }

        ParsedDirectoryEntry entry;
        entry.short_name = std::string(reinterpret_cast<const char*>(raw), 11);
        entry.nt_reserved = raw[12];
        entry.attributes = attributes;
        entry.first_cluster =
            (static_cast<std::uint32_t>(read_le16(raw + 20)) << 16) |
            read_le16(raw + 26);
        entry.size = read_le32(raw + 28);

        if (in_lfn) {
            if (lfn_last == 0) {
                return fail(error, "Falta la última entrada LFN.");
            }
            if (lfn_sum != lfn_checksum(entry.short_name)) {
                return fail(error, "El checksum de una entrada LFN no coincide.");
            }
            std::u16string name;
            for (std::uint32_t sequence = 1; sequence <= lfn_last; ++sequence) {
                const auto part = lfn_parts.find(sequence);
                if (part == lfn_parts.end()) {
                    return fail(error, "Falta una parte de una entrada LFN.");
                }
                name += part->second;
            }
            const std::size_t terminator = name.find(char16_t{0});
            if (terminator != std::u16string::npos) {
                name.resize(terminator);
            }
            entry.long_name = name;
            entry.has_long_name = true;
            lfn_parts.clear();
            lfn_last = 0;
            lfn_sum = 0;
            in_lfn = false;
        }
        entries.push_back(entry);
    }
    return fail(error, "Un directorio no tiene terminador.");
}

const ParsedDirectoryEntry* find_parsed(
    const std::vector<ParsedDirectoryEntry>& entries,
    const FileTreeNode& expected) {
    for (const ParsedDirectoryEntry& entry : entries) {
        if (entry.attributes == 0x08) {
            continue;
        }
        if (expected.name_plan.uses_long_name) {
            if (entry.has_long_name &&
                entry.long_name == expected.name_plan.long_name) {
                return &entry;
            }
        } else if (!entry.has_long_name &&
                   display_short_name(entry) == expected.name) {
            return &entry;
        }
    }
    return nullptr;
}

bool read_directory_data(const FileTreeNode& node, bool is_root,
                         const FatVolumeInfo& info, const FatReader& reader,
                         std::vector<std::uint8_t>& data, std::string& error) {
    if (is_root && info.fs == FileSystemKind::Fat16) {
        data.assign(static_cast<std::size_t>(
                        static_cast<std::uint64_t>(info.root_entries) *
                        kDirectoryEntryBytes),
                    0);
        return read_at(reader, info.root_offset, data.data(), data.size(),
                       error, "raíz FAT16");
    }

    const std::uint64_t clusters =
        directory_cluster_count(node, is_root, info);
    data.assign(static_cast<std::size_t>(clusters * info.cluster_bytes), 0);
    for (std::uint64_t index = 0; index < clusters; ++index) {
        const std::uint64_t offset =
            info.data_offset +
            (static_cast<std::uint64_t>(node.first_cluster) -
             kFirstDataCluster + index) *
                info.cluster_bytes;
        if (!read_at(reader, offset,
                     data.data() + index * info.cluster_bytes,
                     info.cluster_bytes, error, "directorio")) {
            return false;
        }
    }
    return true;
}

bool verify_directory(const FileTreeNode& node, bool is_root,
                      std::uint32_t parent_cluster,
                      const FatVolumeInfo& info, const FatReader& reader,
                      std::string& error) {
    std::vector<std::uint8_t> data;
    if (!read_directory_data(node, is_root, info, reader, data, error)) {
        return false;
    }
    std::vector<ParsedDirectoryEntry> entries;
    if (!parse_directory_bytes(data, entries, error)) {
        return false;
    }

    if (is_root) {
        bool found_label = false;
        for (const ParsedDirectoryEntry& entry : entries) {
            if (entry.attributes == 0x08) {
                if (found_label) {
                    return fail(error, "La raíz tiene más de una etiqueta.");
                }
                found_label = true;
                const std::string label = trim_spaces(entry.short_name);
                if (label != info.volume_label) {
                    return fail(error,
                                "La etiqueta de la raíz no coincide con el BPB.");
                }
            }
        }
        if (!found_label) {
            return fail(error, "La raíz no tiene entrada de etiqueta.");
        }
    } else {
        const ParsedDirectoryEntry* dot = nullptr;
        const ParsedDirectoryEntry* dotdot = nullptr;
        for (const ParsedDirectoryEntry& entry : entries) {
            if (entry.attributes == 0x08) {
                return fail(error,
                            "Un subdirectorio contiene una etiqueta de volumen.");
            }
            if (entry.attributes == 0x10 &&
                trim_spaces(entry.short_name) == ".") {
                dot = &entry;
            } else if (entry.attributes == 0x10 &&
                       trim_spaces(entry.short_name) == "..") {
                dotdot = &entry;
            }
        }
        if (dot == nullptr || dotdot == nullptr) {
            return fail(error, "Un subdirectorio no tiene '.' o '..'.");
        }
        if (dot->first_cluster != node.first_cluster) {
            return fail(error, "La entrada '.' no apunta al directorio.");
        }
        if (dotdot->first_cluster != parent_cluster) {
            return fail(error, "La entrada '..' no apunta al padre.");
        }
    }

    std::size_t child_count = 0;
    for (const FileTreeNode& child : node.children) {
        const ParsedDirectoryEntry* entry = find_parsed(entries, child);
        if (entry == nullptr) {
            return fail(error, "Falta la entrada '" + child.name + "'.");
        }
        ++child_count;
        if (child.directory) {
            if (entry->attributes != 0x10) {
                return fail(error, "La entrada '" + child.name +
                                       "' no es un directorio.");
            }
            if (entry->first_cluster != child.first_cluster) {
                return fail(error, "El clúster de '" + child.name +
                                       "' no coincide con el plan.");
            }
            if (entry->size != 0) {
                return fail(error, "El directorio '" + child.name +
                                       "' tiene tamaño distinto de cero.");
            }
        } else {
            if (entry->attributes != 0x20) {
                return fail(error, "La entrada '" + child.name +
                                       "' no es un archivo.");
            }
            if (entry->first_cluster != child.first_cluster) {
                return fail(error, "El clúster de '" + child.name +
                                       "' no coincide con el plan.");
            }
            if (entry->size != static_cast<std::uint32_t>(child.size_bytes)) {
                return fail(error, "El tamaño de '" + child.name +
                                       "' no coincide con el plan.");
            }
        }
    }

    std::size_t expected_entries = child_count + (is_root ? 1 : 2);
    if (entries.size() != expected_entries) {
        return fail(error, "Un directorio tiene entradas inesperadas.");
    }

    for (const FileTreeNode& child : node.children) {
        if (child.directory &&
            !verify_directory(child, false,
                              is_root ? 0 : node.first_cluster, info, reader,
                              error)) {
            return false;
        }
    }
    return true;
}

bool verify_file_content(const FileTreeNode& file,
                         const FatVolumeInfo& info, const FatReader& reader,
                         std::string& error) {
    if (file.size_bytes == 0) {
        if (file.first_cluster != 0) {
            return fail(error, "El archivo vacío '" + file.path +
                                   "' tiene clúster asignado.");
        }
        return true;
    }

    const std::uint64_t clusters =
        (file.size_bytes + info.cluster_bytes - 1) / info.cluster_bytes;
    Sha256 hash;
    std::vector<std::uint8_t> cluster(info.cluster_bytes, 0);
    std::uint64_t remaining = file.size_bytes;

    for (std::uint64_t index = 0; index < clusters; ++index) {
        const std::uint64_t offset =
            info.data_offset +
            (static_cast<std::uint64_t>(file.first_cluster) -
             kFirstDataCluster + index) *
                info.cluster_bytes;
        if (!read_at(reader, offset, cluster.data(), cluster.size(), error,
                     "archivo '" + file.path + "'")) {
            return false;
        }
        const std::size_t take = static_cast<std::size_t>(
            std::min<std::uint64_t>(remaining, info.cluster_bytes));
        hash.update(cluster.data(), take);
        remaining -= take;
        for (std::size_t tail = take; tail < cluster.size(); ++tail) {
            if (cluster[tail] != 0) {
                return fail(error, "El relleno del archivo '" + file.path +
                                       "' no es cero.");
            }
        }
    }

    if (!file.sha256.empty()) {
        const std::string actual = hash.finish_hex();
        if (actual != file.sha256) {
            return fail(error, "El SHA-256 de '" + file.path +
                                   "' no coincide con el contenido.");
        }
    }
    return true;
}

bool verify_files(const FileTreeNode& node, const FatVolumeInfo& info,
                  const FatReader& reader, std::string& error) {
    for (const FileTreeNode& child : node.children) {
        if (child.directory) {
            if (!verify_files(child, info, reader, error)) {
                return false;
            }
        } else if (!verify_file_content(child, info, reader, error)) {
            return false;
        }
    }
    return true;
}

bool verify_fsinfo(const FatVolumeInfo& info, const FatVolumePlan& expected,
                   const std::vector<std::uint8_t>& boot,
                   const FatReader& reader, std::string& error) {
    if (info.fs != FileSystemKind::Fat32) {
        return true;
    }

    std::vector<std::uint8_t> fsinfo(info.sector_size, 0);
    std::vector<std::uint8_t> fsinfo_copy(info.sector_size, 0);
    std::vector<std::uint8_t> backup(info.sector_size, 0);
    if (!read_at(reader, info.sector_size, fsinfo.data(), fsinfo.size(), error,
                 "FSInfo") ||
        !read_at(reader, 6ull * info.sector_size, backup.data(), backup.size(),
                 error, "copia del boot sector") ||
        !read_at(reader, 7ull * info.sector_size, fsinfo_copy.data(),
                 fsinfo_copy.size(), error, "copia del FSInfo")) {
        return false;
    }
    if (backup != boot) {
        return fail(error, "La copia del boot sector no coincide.");
    }
    if (fsinfo != fsinfo_copy) {
        return fail(error, "Las dos copias del FSInfo no coinciden.");
    }
    if (read_le32(fsinfo.data()) != 0x41615252u ||
        read_le32(fsinfo.data() + 484) != 0x61417272u ||
        read_le32(fsinfo.data() + 508) != 0xAA550000u) {
        return fail(error, "Las firmas del FSInfo no son válidas.");
    }
    if (read_le32(fsinfo.data() + 488) != expected.free_clusters) {
        return fail(error, "El FSInfo no coincide con los clústeres libres.");
    }
    if (read_le32(fsinfo.data() + 492) != expected.next_free_cluster) {
        return fail(error, "El FSInfo no coincide con el próximo clúster libre.");
    }
    return true;
}

} // namespace

bool verify_fat_volume(const FatVolumeSpec& spec, const FileTree& expected,
                       const FatReader& reader, FatVerifyReport& report) {
    report = FatVerifyReport{};
    if (!reader) {
        return fail(report.error,
                    "No hay lector para verificar el volumen FAT.");
    }

    FatVolumePlan plan;
    if (!plan_fat_volume(spec, expected, plan, report.error)) {
        return false;
    }

    std::vector<std::uint8_t> boot(spec.sector_size, 0);
    if (!read_at(reader, 0, boot.data(), boot.size(), report.error,
                 "sector de arranque")) {
        return false;
    }
    if (!parse_boot_sector(boot, report.info, report.error)) {
        return false;
    }
    if (!compare_geometry(report.info, plan.info, report.error)) {
        return false;
    }
    if (!verify_fsinfo(report.info, plan, boot, reader, report.error)) {
        return false;
    }
    if (!compare_fat_copies(reader, report.info, report.error)) {
        return false;
    }

    FatTableView fat(reader, report.info);
    std::vector<VerifyRun> runs;
    if (!collect_runs(plan.tree.root, true, report.info, runs, report.error)) {
        return false;
    }
    if (!verify_allocation(fat, runs, report.info, plan, report.error)) {
        return false;
    }
    if (!verify_directory(plan.tree.root, true, 0, report.info, reader,
                          report.error)) {
        return false;
    }
    if (!verify_files(plan.tree.root, report.info, reader, report.error)) {
        return false;
    }

    report.ok = true;
    return true;
}

} // namespace booteable
