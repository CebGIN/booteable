#include "fs/FatLayout.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>

#include "domain/Validation.hpp"

namespace booteable {
namespace {

constexpr std::uint32_t kReservedSectors = 32;
constexpr std::uint32_t kFatCount = 2;
constexpr std::uint32_t kFat16RootEntries = 512;
constexpr std::uint32_t kFat16MinimumClusters = 4085;
constexpr std::uint32_t kFat16MaximumClusters = 65524;
constexpr std::uint32_t kFat32MinimumClusters = 65525;
constexpr std::uint32_t kFat32MaximumClusters = 0x0FFFFFF5u;
constexpr std::uint32_t kFat16MaximumFatSectors = 65535;
constexpr std::uint64_t kMaxSectors32 = 0xFFFFFFFFull;
constexpr std::size_t kDirectoryEntryBytes = 32;
constexpr std::uint32_t kFirstDataCluster = 2;

bool is_fat_forbidden(unsigned char value) {
    switch (value) {
    case '"':
    case '*':
    case '/':
    case ':':
    case '<':
    case '>':
    case '?':
    case '\\':
    case '|':
        return true;
    default:
        return false;
    }
}

bool validate_label(const std::string& label, std::string& error) {
    if (label.empty() || label.size() > kMaxVolumeLabelLength) {
        error = "La etiqueta debe tener entre 1 y 11 caracteres.";
        return false;
    }
    if (label.front() == ' ') {
        error = "La etiqueta no puede empezar con un espacio.";
        return false;
    }
    for (char character : label) {
        const unsigned char value = static_cast<unsigned char>(character);
        if (value < 0x20 || value > 0x7E) {
            error = "La etiqueta solo admite ASCII imprimible.";
            return false;
        }
        if (value >= 'a' && value <= 'z') {
            error = "La etiqueta debe usar mayúsculas.";
            return false;
        }
        if (is_fat_forbidden(value)) {
            error = "La etiqueta contiene un carácter no válido en FAT.";
            return false;
        }
    }
    return true;
}

std::string volume_error(FileSystemKind fs) {
    return fs == FileSystemKind::Fat16
               ? "El volumen no entra en FAT16; elegí FAT32."
               : "El volumen no entra en FAT32.";
}

std::string chosen_cluster_error(FileSystemKind fs) {
    return fs == FileSystemKind::Fat16
               ? "El clúster elegido no entra en FAT16."
               : "El clúster elegido no entra en FAT32.";
}

std::uint32_t entry_bytes_for(FileSystemKind fs) {
    return fs == FileSystemKind::Fat16 ? 2u : 4u;
}

bool clusters_belong_to_family(FileSystemKind fs, std::uint64_t clusters) {
    if (fs == FileSystemKind::Fat16) {
        return clusters >= kFat16MinimumClusters &&
               clusters <= kFat16MaximumClusters;
    }
    return clusters >= kFat32MinimumClusters &&
           clusters <= kFat32MaximumClusters;
}

std::uint64_t root_dir_sectors_for(FileSystemKind fs,
                                   std::uint32_t sector_size) {
    if (fs != FileSystemKind::Fat16) {
        return 0;
    }
    return (static_cast<std::uint64_t>(kFat16RootEntries) *
                kDirectoryEntryBytes +
            sector_size - 1) /
           sector_size;
}

std::uint64_t clusters_for_fat(std::uint64_t total_sectors,
                               std::uint32_t reserved_sectors,
                               std::uint32_t fat_sectors,
                               std::uint64_t root_dir_sectors,
                               std::uint32_t cluster_sectors) {
    const std::uint64_t overhead =
        static_cast<std::uint64_t>(reserved_sectors) +
        static_cast<std::uint64_t>(kFatCount) * fat_sectors + root_dir_sectors;
    if (total_sectors <= overhead) {
        return 0;
    }
    return (total_sectors - overhead) / cluster_sectors;
}

// Intenta una geometría con un tamaño de clúster concreto. No devuelve detalles
// del fallo: el llamador decide si prueba otro clúster o informa el error.
bool try_geometry(const FatVolumeSpec& spec, std::uint32_t cluster_bytes,
                  FatVolumeInfo& info) {
    const std::uint32_t sector = spec.sector_size;
    const std::uint64_t total_sectors = spec.volume_bytes / sector;
    const std::uint32_t cluster_sectors = cluster_bytes / sector;
    const std::uint64_t root_dir_sectors =
        root_dir_sectors_for(spec.fs, sector);
    const std::uint32_t entry_bytes = entry_bytes_for(spec.fs);
    const std::uint32_t root_entries =
        spec.fs == FileSystemKind::Fat16 ? kFat16RootEntries : 0;

    std::uint32_t fat_sectors = 1;
    std::uint64_t clusters = 0;
    bool solved = false;
    for (int iteration = 0; iteration < 64; ++iteration) {
        const std::uint64_t current_clusters = clusters_for_fat(
            total_sectors, kReservedSectors, fat_sectors, root_dir_sectors,
            cluster_sectors);
        if (current_clusters == 0) {
            break;
        }
        const std::uint64_t entries = current_clusters + 2;
        const std::uint64_t needed =
            (entries * entry_bytes + sector - 1) / sector;
        if (needed == 0 || needed > kMaxSectors32) {
            break;
        }
        if (needed <= fat_sectors) {
            clusters = current_clusters;
            solved = true;
            break;
        }
        fat_sectors = static_cast<std::uint32_t>(needed);
    }
    if (!solved) {
        return false;
    }

    // La FAT más chica que sigue siendo suficiente. Así dos builds con la misma
    // entrada eligen exactamente la misma geometría.
    while (fat_sectors > 1) {
        const std::uint32_t candidate = fat_sectors - 1;
        const std::uint64_t candidate_clusters = clusters_for_fat(
            total_sectors, kReservedSectors, candidate, root_dir_sectors,
            cluster_sectors);
        if (candidate_clusters == 0) {
            break;
        }
        const std::uint64_t entries = candidate_clusters + 2;
        const std::uint64_t needed =
            (entries * entry_bytes + sector - 1) / sector;
        if (needed > candidate) {
            break;
        }
        fat_sectors = candidate;
        clusters = candidate_clusters;
    }

    if (!clusters_belong_to_family(spec.fs, clusters)) {
        return false;
    }
    if (spec.fs == FileSystemKind::Fat16 &&
        fat_sectors > kFat16MaximumFatSectors) {
        return false;
    }
    if (total_sectors > kMaxSectors32) {
        return false;
    }

    info = FatVolumeInfo{};
    info.fs = spec.fs;
    info.sector_size = sector;
    info.cluster_bytes = cluster_bytes;
    info.cluster_sectors = cluster_sectors;
    info.reserved_sectors = kReservedSectors;
    info.fat_count = kFatCount;
    info.fat_sectors = fat_sectors;
    info.root_entries = root_entries;
    info.total_sectors = total_sectors;
    info.cluster_count = static_cast<std::uint32_t>(clusters);
    info.root_cluster = spec.fs == FileSystemKind::Fat32 ? kFirstDataCluster : 0;
    info.root_dir_sectors = root_dir_sectors;
    info.first_data_sector =
        static_cast<std::uint64_t>(kReservedSectors) +
        static_cast<std::uint64_t>(kFatCount) * fat_sectors + root_dir_sectors;
    info.fat_offset =
        static_cast<std::uint64_t>(kReservedSectors) * sector;
    info.fat2_offset =
        info.fat_offset + static_cast<std::uint64_t>(fat_sectors) * sector;
    info.data_offset = info.first_data_sector * sector;
    info.root_offset = spec.fs == FileSystemKind::Fat16
                           ? info.fat2_offset +
                                 static_cast<std::uint64_t>(fat_sectors) * sector
                           : info.data_offset;
    info.volume_bytes = total_sectors * sector;
    info.hidden_sectors = spec.hidden_sectors;
    info.volume_label = spec.volume_label;
    info.uses_fsinfo = spec.fs == FileSystemKind::Fat32;
    return true;
}

std::uint64_t directory_entries(const FileTreeNode& node, bool is_root) {
    std::uint64_t entries = is_root ? 1 : 2;
    for (const FileTreeNode& child : node.children) {
        entries += child.name_plan.entries;
    }
    return entries;
}

struct AllocationContext {
    const FatVolumeInfo& info;
    std::uint32_t next_cluster = kFirstDataCluster;
    std::uint32_t used_clusters = 0;
};

bool reserve_clusters(AllocationContext& context, std::uint64_t clusters,
                      std::uint32_t& first_cluster, std::string& error) {
    if (clusters == 0) {
        first_cluster = 0;
        return true;
    }
    const std::uint64_t available =
        static_cast<std::uint64_t>(context.info.cluster_count) -
        context.used_clusters;
    if (clusters > available ||
        context.next_cluster >
            context.info.cluster_count + kFirstDataCluster - 1) {
        error = "El volumen no tiene espacio para el árbol de archivos "
                "(necesita " +
                std::to_string(clusters) + " clústeres, quedan " +
                std::to_string(available) + ").";
        return false;
    }
    first_cluster = context.next_cluster;
    context.used_clusters += static_cast<std::uint32_t>(clusters);
    context.next_cluster += static_cast<std::uint32_t>(clusters);
    return true;
}

bool allocate_file(FileTreeNode& node, AllocationContext& context,
                   std::string& error) {
    if (node.size_bytes > kFatMaxFileBytes) {
        error = "El archivo '" + node.path + "' mide " +
                bytes_text(node.size_bytes) +
                " y FAT32/FAT16 admite 4 GiB − 1.";
        return false;
    }
    const std::uint64_t clusters =
        (node.size_bytes + context.info.cluster_bytes - 1) /
        context.info.cluster_bytes;
    return reserve_clusters(context, clusters, node.first_cluster, error);
}

bool allocate_directory(FileTreeNode& node, bool is_root,
                        std::uint32_t parent_cluster,
                        AllocationContext& context, std::string& error) {
    const std::uint64_t entries = directory_entries(node, is_root) + 1;
    if (entries > 0xFFFFFFFFull / kDirectoryEntryBytes) {
        error = "El directorio es demasiado grande para FAT.";
        return false;
    }
    const std::uint64_t bytes = entries * kDirectoryEntryBytes;

    if (is_root && context.info.fs == FileSystemKind::Fat16) {
        if (entries > context.info.root_entries) {
            error = "La raíz de FAT16 no tiene espacio para el árbol.";
            return false;
        }
        node.first_cluster = 0;
    } else {
        const std::uint64_t clusters =
            (bytes + context.info.cluster_bytes - 1) /
            context.info.cluster_bytes;
        if (!reserve_clusters(context, clusters, node.first_cluster, error)) {
            return false;
        }
    }

    (void)parent_cluster;
    for (FileTreeNode& child : node.children) {
        if (child.name_plan.entries == 0) {
            error = "El árbol no tiene nombres FAT asignados.";
            return false;
        }
        if (child.directory) {
            if (!allocate_directory(child, false, node.first_cluster, context,
                                    error)) {
                return false;
            }
        } else if (!allocate_file(child, context, error)) {
            return false;
        }
    }
    return true;
}

std::uint64_t sum_file_bytes(const FileTreeNode& node, bool& ok) {
    std::uint64_t total = 0;
    if (!node.directory) {
        return node.size_bytes;
    }
    for (const FileTreeNode& child : node.children) {
        if (child.directory) {
            const std::uint64_t child_total = sum_file_bytes(child, ok);
            if (!ok) {
                return 0;
            }
            std::uint64_t added = 0;
            if (!checked_add(total, child_total, added)) {
                ok = false;
                return 0;
            }
            total = added;
        } else {
            std::uint64_t added = 0;
            if (!checked_add(total, child.size_bytes, added)) {
                ok = false;
                return 0;
            }
            total = added;
        }
    }
    return total;
}

} // namespace

bool validate_fat_label(const std::string& label, std::string& error) {
    return validate_label(label, error);
}

bool compute_fat_geometry(const FatVolumeSpec& spec, FatVolumeInfo& info,
                          std::string& error) {
    error.clear();
    if (!is_supported_sector(spec.sector_size)) {
        error = "El sector lógico debe ser 512 o 4096.";
        return false;
    }
    if (spec.volume_bytes == 0) {
        error = "El volumen debe tener un tamaño mayor que cero.";
        return false;
    }
    if (spec.volume_bytes % spec.sector_size != 0) {
        error = "El volumen no es múltiplo del sector lógico.";
        return false;
    }
    if (spec.hidden_sectors > 0xFFFFFFFFull) {
        error = "Los sectores ocultos no entran en el BPB.";
        return false;
    }
    const std::uint64_t total_sectors = spec.volume_bytes / spec.sector_size;
    if (total_sectors > kMaxSectors32) {
        error = volume_error(spec.fs);
        return false;
    }
    if (spec.cluster_bytes != 0) {
        if (!is_supported_cluster_size(spec.cluster_bytes)) {
            error = "El clúster debe ser una potencia de dos entre 512 B y 64 KiB.";
            return false;
        }
        if (spec.cluster_bytes < spec.sector_size) {
            error = "El clúster no puede ser menor que el sector lógico.";
            return false;
        }
    }

    const std::uint32_t first_cluster =
        std::max<std::uint32_t>(kMinClusterBytes, spec.sector_size);
    for (std::uint32_t cluster = first_cluster;
         cluster <= kMaxClusterBytes; cluster <<= 1) {
        if (spec.cluster_bytes != 0 && cluster != spec.cluster_bytes) {
            continue;
        }
        if (try_geometry(spec, cluster, info)) {
            return true;
        }
    }

    error = spec.cluster_bytes != 0 ? chosen_cluster_error(spec.fs)
                                    : volume_error(spec.fs);
    return false;
}

bool plan_fat_volume(const FatVolumeSpec& spec, const FileTree& tree,
                     FatVolumePlan& plan, std::string& error) {
    error.clear();
    plan = FatVolumePlan{};

    if (!validate_label(spec.volume_label, error)) {
        return false;
    }
    if (!compute_fat_geometry(spec, plan.info, error)) {
        return false;
    }

    bool sum_ok = true;
    const std::uint64_t data_bytes = sum_file_bytes(tree.root, sum_ok);
    if (!sum_ok) {
        error = "El árbol de archivos es demasiado grande para calcular la "
                "capacidad.";
        return false;
    }
    plan.data_bytes = data_bytes;

    plan.tree = tree;
    AllocationContext context{plan.info};
    if (!allocate_directory(plan.tree.root, true, 0, context, error)) {
        return false;
    }

    plan.info.used_clusters = context.used_clusters;
    plan.info.root_cluster = plan.tree.root.first_cluster;
    plan.free_clusters =
        plan.info.cluster_count - plan.info.used_clusters;
    plan.next_free_cluster =
        plan.free_clusters == 0 ? 0xFFFFFFFFu : context.next_cluster;
    return true;
}

} // namespace booteable
