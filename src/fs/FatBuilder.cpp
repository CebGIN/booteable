#include "fs/FatBuilder.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <memory>
#include <set>
#include <vector>

#include "core/Bytes.hpp"

namespace booteable {
namespace {

constexpr std::uint32_t kFatCount = 2;
constexpr std::uint32_t kReservedFat32 = 32;
constexpr std::uint32_t kReservedFat16 = 1;
constexpr std::uint32_t kRootCluster = 2;
constexpr std::uint16_t kFixedDate = 0x5C21u;
constexpr std::uint16_t kFixedTime = 0u;
constexpr std::uint32_t kVolumeId = 0x424F4F54u; // "BOOT"
constexpr std::uint32_t kMaxDirectoryEntries = 65536;

struct BuildNode {
    std::string name;
    bool directory = false;
    std::uint64_t size_bytes = 0;
    FatReadSource read;
    std::vector<std::unique_ptr<BuildNode>> children;
    std::string short_name; // exactamente 11 bytes
    bool needs_lfn = false;
    std::uint32_t first_cluster = 0;
    std::vector<std::uint32_t> clusters;
};

std::string lower_ascii(const std::string& text) {
    std::string result = text;
    for (char& character : result) {
        if (character >= 'A' && character <= 'Z') {
            character = static_cast<char>(character - 'A' + 'a');
        }
    }
    return result;
}

bool is_name_character(char character) {
    const unsigned char value = static_cast<unsigned char>(character);
    if (value < 0x20 || value > 0x7E) {
        return false;
    }
    switch (character) {
    case '"':
    case '*':
    case '/':
    case ':':
    case '<':
    case '>':
    case '?':
    case '\\':
    case '|':
        return false;
    default:
        return true;
    }
}

void add_error(std::string& error, const std::string& message) {
    if (error.empty()) {
        error = message;
    }
}

bool validate_path(const std::string& path, std::vector<std::string>& parts,
                   std::string& error) {
    parts.clear();
    if (path.empty()) {
        error = "La ruta de un archivo está vacía.";
        return false;
    }
    if (path.front() == '/' || path.find('\\') != std::string::npos) {
        error = "La ruta '" + path + "' debe ser relativa y usar '/'.";
        return false;
    }

    std::size_t start = 0;
    while (start <= path.size()) {
        const std::size_t slash = path.find('/', start);
        const std::size_t end =
            slash == std::string::npos ? path.size() : slash;
        const std::string part = path.substr(start, end - start);
        if (part.empty()) {
            error = "La ruta '" + path + "' tiene un componente vacío.";
            return false;
        }
        if (part == "." || part == "..") {
            error = "La ruta '" + path + "' no puede contener '.' ni '..'.";
            return false;
        }
        if (part.size() > 255) {
            error = "Un componente de '" + path + "' supera 255 caracteres.";
            return false;
        }
        if (part.back() == ' ' || part.back() == '.') {
            error = "Un componente de '" + path +
                    "' no puede terminar en espacio ni punto.";
            return false;
        }
        for (char character : part) {
            if (!is_name_character(character)) {
                error = "La ruta '" + path + "' contiene un carácter no válido.";
                return false;
            }
        }
        parts.push_back(part);
        if (slash == std::string::npos) {
            break;
        }
        start = slash + 1;
    }
    return true;
}

BuildNode* find_child(BuildNode& parent, const std::string& name) {
    const std::string wanted = lower_ascii(name);
    for (const std::unique_ptr<BuildNode>& child : parent.children) {
        if (lower_ascii(child->name) == wanted) {
            return child.get();
        }
    }
    return nullptr;
}

bool insert_file(BuildNode& root, const std::vector<std::string>& parts,
                 std::uint64_t size_bytes, const FatReadSource& read,
                 std::string& error) {
    BuildNode* current = &root;
    for (std::size_t index = 0; index + 1 < parts.size(); ++index) {
        BuildNode* existing = find_child(*current, parts[index]);
        if (existing == nullptr) {
            auto directory = std::make_unique<BuildNode>();
            directory->name = parts[index];
            directory->directory = true;
            current->children.push_back(std::move(directory));
            current = current->children.back().get();
        } else if (!existing->directory) {
            error = "La ruta '" + parts[index] +
                    "' choca con un archivo existente.";
            return false;
        } else {
            current = existing;
        }
    }

    const std::string& file_name = parts.back();
    if (find_child(*current, file_name) != nullptr) {
        error = "La ruta se repite en el árbol: '" + file_name + "'.";
        return false;
    }
    if (size_bytes > kFatMaxFileBytes) {
        error = "El archivo '" + file_name + "' supera el límite de 4 GiB − 1.";
        return false;
    }

    auto file = std::make_unique<BuildNode>();
    file->name = file_name;
    file->directory = false;
    file->size_bytes = size_bytes;
    file->read = read;
    current->children.push_back(std::move(file));
    return true;
}

void sort_children(BuildNode& node) {
    std::sort(node.children.begin(), node.children.end(),
              [](const std::unique_ptr<BuildNode>& left,
                 const std::unique_ptr<BuildNode>& right) {
                  return lower_ascii(left->name) < lower_ascii(right->name);
              });
    for (const std::unique_ptr<BuildNode>& child : node.children) {
        if (child->directory) {
            sort_children(*child);
        }
    }
}

bool split_short(const std::string& name, std::string& base,
                 std::string& extension) {
    if (name.empty() || name.back() == '.') {
        return false;
    }
    const std::size_t dot = name.rfind('.');
    if (dot == std::string::npos) {
        base = name;
        extension.clear();
    } else {
        base = name.substr(0, dot);
        extension = name.substr(dot + 1);
        if (base.find('.') != std::string::npos) {
            return false;
        }
    }
    if (base.empty() || base.size() > 8 || extension.size() > 3) {
        return false;
    }
    for (char character : base) {
        if (!is_name_character(character) || character == ' ' ||
            character == '.') {
            return false;
        }
    }
    for (char character : extension) {
        if (!is_name_character(character) || character == ' ' ||
            character == '.') {
            return false;
        }
    }
    return true;
}

std::string upper_ascii(const std::string& text) {
    std::string result = text;
    for (char& character : result) {
        if (character >= 'a' && character <= 'z') {
            character = static_cast<char>(character - 'a' + 'A');
        }
    }
    return result;
}

std::string pad_field(const std::string& text, std::size_t size) {
    std::string result = text.substr(0, size);
    result.resize(size, ' ');
    return result;
}

std::string short_display(const std::string& short_name) {    std::string base = short_name.substr(0, 8);
    std::string extension = short_name.substr(8, 3);
    while (!base.empty() && base.back() == ' ') {
        base.pop_back();
    }
    while (!extension.empty() && extension.back() == ' ') {
        extension.pop_back();
    }
    return extension.empty() ? base : base + "." + extension;
}

std::string sanitize_short_piece(const std::string& text,
                                 std::size_t maximum) {
    std::string result;
    for (char character : upper_ascii(text)) {
        if (result.size() == maximum) {
            break;
        }
        if ((character >= 'A' && character <= 'Z') ||
            (character >= '0' && character <= '9') || character == '_' ||
            character == '-' || character == '~') {
            result.push_back(character);
        } else {
            result.push_back('_');
        }
    }
    return result;
}

std::string make_unique_short(const std::string& name,
                              std::set<std::string>& used) {
    std::string base;
    std::string extension;
    if (split_short(name, base, extension)) {
        const std::string candidate =
            pad_field(upper_ascii(base), 8) +
            pad_field(upper_ascii(extension), 3);
        if (used.insert(candidate).second) {
            return candidate;
        }
    }

    std::string raw_base = name;
    std::string raw_extension;
    const std::size_t dot = name.rfind('.');
    if (dot != std::string::npos) {
        raw_base = name.substr(0, dot);
        raw_extension = name.substr(dot + 1);
    }
    const std::string sanitized_extension =
        sanitize_short_piece(raw_extension, 3);
    const std::string sanitized_base =
        sanitize_short_piece(raw_base.empty() ? "FILE" : raw_base, 8);

    for (std::uint32_t number = 1; number < 100000; ++number) {
        const std::string suffix = "~" + std::to_string(number);
        const std::size_t keep =
            suffix.size() >= 8 ? 0 : 8 - suffix.size();
        const std::string candidate =
            pad_field(sanitized_base.substr(0, keep) + suffix, 8) +
            pad_field(sanitized_extension, 3);
        if (used.insert(candidate).second) {
            return candidate;
        }
    }
    return {};
}

bool assign_short_names(BuildNode& node, const std::string& volume_label,
                        std::string& error) {
    std::set<std::string> used;
    if (node.name.empty()) {
        used.insert(pad_field(upper_ascii(volume_label), 11));
    }

    for (const std::unique_ptr<BuildNode>& child : node.children) {
        child->short_name = make_unique_short(child->name, used);
        if (child->short_name.empty()) {
            error = "No se pudo generar un nombre corto para '" + child->name +
                    "'.";
            return false;
        }
        child->needs_lfn =
            child->name != short_display(child->short_name);
    }
    for (const std::unique_ptr<BuildNode>& child : node.children) {
        if (child->directory &&
            !assign_short_names(*child, volume_label, error)) {
            return false;
        }
    }
    return true;
}

std::size_t lfn_entry_count(const BuildNode& node) {
    if (!node.needs_lfn) {
        return 0;
    }
    return (node.name.size() + 1 + 12) / 13;
}

std::size_t directory_entry_count(const BuildNode& directory,
                                  bool is_root) {
    std::size_t count = is_root ? 1 : 2; // etiqueta o . y ..
    for (const std::unique_ptr<BuildNode>& child : directory.children) {
        count += 1 + lfn_entry_count(*child);
    }
    return count;
}

std::uint8_t lfn_checksum(const std::string& short_name) {
    std::uint8_t sum = 0;
    for (std::size_t index = 0; index < 11; ++index) {
        sum = static_cast<std::uint8_t>(
            ((sum & 1u) << 7) + (sum >> 1) +
            static_cast<std::uint8_t>(short_name[index]));
    }
    return sum;
}

void append_lfn_entries(std::vector<std::uint8_t>& out,
                        const std::string& name,
                        const std::string& short_name) {
    if ((name.size() + 1 + 12) / 13 == 0) {
        return;
    }

    std::vector<std::uint16_t> characters;
    characters.reserve(name.size() + 1);
    for (char character : name) {
        characters.push_back(static_cast<std::uint16_t>(
            static_cast<unsigned char>(character)));
    }
    characters.push_back(0);

    const std::size_t count = (characters.size() + 12) / 13;
    const std::uint8_t checksum = lfn_checksum(short_name);

    for (std::size_t sequence = count; sequence >= 1; --sequence) {
        std::array<std::uint8_t, 32> entry{};
        entry.fill(0xFF);
        entry[0] = static_cast<std::uint8_t>(
            (sequence == count ? 0x40u : 0u) | sequence);
        entry[11] = 0x0F;
        entry[12] = 0;
        entry[13] = checksum;
        entry[26] = 0;
        entry[27] = 0;

        const std::size_t chunk = (sequence - 1) * 13;
        for (std::size_t index = 0; index < 13; ++index) {
            const std::size_t source = chunk + index;
            const std::uint16_t value =
                source < characters.size() ? characters[source] : 0xFFFFu;
            std::size_t offset = 0;
            if (index < 5) {
                offset = 1 + index * 2;
            } else if (index < 11) {
                offset = 14 + (index - 5) * 2;
            } else {
                offset = 28 + (index - 11) * 2;
            }
            put_le16(entry.data() + offset, value);
        }
        out.insert(out.end(), entry.begin(), entry.end());
    }
}

void append_short_entry(std::vector<std::uint8_t>& out,
                        const std::string& short_name,
                        std::uint8_t attributes, std::uint32_t first_cluster,
                        std::uint32_t size, bool fat32) {
    std::array<std::uint8_t, 32> entry{};
    std::memcpy(entry.data(), short_name.data(), 11);
    entry[11] = attributes;
    entry[12] = 0;
    entry[13] = 0;
    put_le16(entry.data() + 14, kFixedTime);
    put_le16(entry.data() + 16, kFixedDate);
    put_le16(entry.data() + 18, kFixedDate);
    put_le16(entry.data() + 20,
             fat32 ? static_cast<std::uint16_t>((first_cluster >> 16) & 0xFFFFu)
                   : 0);
    put_le16(entry.data() + 22, kFixedTime);
    put_le16(entry.data() + 24, kFixedDate);
    put_le16(entry.data() + 26,
             static_cast<std::uint16_t>(first_cluster & 0xFFFFu));
    put_le32(entry.data() + 28, size);
    out.insert(out.end(), entry.begin(), entry.end());
}

void append_volume_label(std::vector<std::uint8_t>& out,
                         const std::string& volume_label) {
    append_short_entry(out, pad_field(upper_ascii(volume_label), 11), 0x08, 0,
                       0, false);
}

void append_dot_entries(std::vector<std::uint8_t>& out,
                        std::uint32_t current_cluster,
                        std::uint32_t parent_cluster, bool fat32) {
    append_short_entry(out, ".          ", 0x10, current_cluster, 0, fat32);
    append_short_entry(out, "..         ", 0x10, parent_cluster, 0, fat32);
}

bool build_directory_bytes(const BuildNode& directory, bool is_root,
                           const std::string& volume_label,
                           std::uint32_t parent_cluster, bool fat32,
                           const FatVolumePlan& plan,
                           std::vector<std::uint8_t>& out,
                           std::string& error) {
    out.clear();
    if (is_root) {
        append_volume_label(out, volume_label);
    } else {
        append_dot_entries(out, directory.first_cluster, parent_cluster, fat32);
    }

    for (const std::unique_ptr<BuildNode>& child : directory.children) {
        if (child->needs_lfn) {
            append_lfn_entries(out, child->name, child->short_name);
        }
        const std::uint8_t attributes = child->directory ? 0x10 : 0x20;
        const std::uint32_t size =
            child->directory ? 0 : static_cast<std::uint32_t>(
                                       std::min<std::uint64_t>(
                                           child->size_bytes, 0xFFFFFFFFull));
        append_short_entry(out, child->short_name, attributes,
                           child->first_cluster, size, fat32);
    }

    if (out.size() / 32 > kMaxDirectoryEntries) {
        error = "El directorio '" + directory.name + "' tiene demasiadas entradas.";
        return false;
    }

    if (is_root && !fat32) {
        const std::uint64_t root_bytes =
            static_cast<std::uint64_t>(plan.root_entries) * 32;
        if (out.size() + 32 > root_bytes) {
            error = "El directorio raíz no entra en FAT16; elegí FAT32.";
            return false;
        }
        return true;
    }

    const std::uint64_t required =
        static_cast<std::uint64_t>(out.size()) + 32;
    const std::uint64_t clusters =
        (required + plan.cluster_bytes - 1) / plan.cluster_bytes;
    if (clusters > directory.clusters.size()) {
        error = "El directorio '" + directory.name + "' no tiene clústeres asignados.";
        return false;
    }

    out.resize(static_cast<std::size_t>(clusters) * plan.cluster_bytes, 0);
    return true;
}

std::size_t file_cluster_count(const BuildNode& node,
                               const FatVolumePlan& plan) {
    if (node.size_bytes == 0) {
        return 0;
    }
    return static_cast<std::size_t>(
        (node.size_bytes + plan.cluster_bytes - 1) / plan.cluster_bytes);
}

std::size_t directory_cluster_count(const BuildNode& directory, bool is_root,
                                    const std::string& volume_label,
                                    const FatVolumePlan& plan) {
    const std::size_t entries = directory_entry_count(directory, is_root);
    if (is_root && plan.fs == FileSystemKind::Fat16) {
        (void)volume_label;
        return 0;
    }
    const std::uint64_t required =
        static_cast<std::uint64_t>(entries) * 32 + 32;
    return static_cast<std::size_t>(
        (required + plan.cluster_bytes - 1) / plan.cluster_bytes);
}

bool allocate_clusters(std::size_t count, const FatVolumePlan& plan,
                       std::uint32_t& next_cluster,
                       std::vector<std::uint32_t>& out, std::string& error) {
    out.clear();
    if (count == 0) {
        return true;
    }
    if (next_cluster < 2) {
        next_cluster = 2;
    }
    const std::uint64_t last = 2ull + plan.cluster_count - 1;
    if (static_cast<std::uint64_t>(next_cluster) + count - 1 > last) {
        error = "El contenido no entra en el volumen FAT.";
        return false;
    }
    for (std::size_t index = 0; index < count; ++index) {
        out.push_back(next_cluster++);
    }
    return true;
}

bool allocate_directories(BuildNode& directory, bool is_root,
                          const FatVolumePlan& plan,
                          const std::string& volume_label,
                          std::uint32_t& next_cluster, std::string& error) {
    if (!is_root) {
        const std::size_t count = directory_cluster_count(
            directory, false, volume_label, plan);
        if (!allocate_clusters(count, plan, next_cluster, directory.clusters,
                               error)) {
            return false;
        }
        if (directory.clusters.empty()) {
            error = "Un directorio quedó sin clúster inicial.";
            return false;
        }
        directory.first_cluster = directory.clusters.front();
    }

    for (const std::unique_ptr<BuildNode>& child : directory.children) {
        if (child->directory &&
            !allocate_directories(*child, false, plan, volume_label,
                                  next_cluster, error)) {
            return false;
        }
    }
    return true;
}

bool allocate_files(BuildNode& directory, const FatVolumePlan& plan,
                    std::uint32_t& next_cluster, std::string& error) {
    for (const std::unique_ptr<BuildNode>& child : directory.children) {
        if (child->directory) {
            continue;
        }
        const std::size_t count = file_cluster_count(*child, plan);
        if (!allocate_clusters(count, plan, next_cluster, child->clusters,
                               error)) {
            return false;
        }
        child->first_cluster =
            child->clusters.empty() ? 0 : child->clusters.front();
    }
    for (const std::unique_ptr<BuildNode>& child : directory.children) {
        if (child->directory &&
            !allocate_files(*child, plan, next_cluster, error)) {
            return false;
        }
    }
    return true;
}

std::vector<std::uint8_t> make_boot_sector(const FatVolumePlan& plan,
                                           const std::string& volume_label) {
    std::vector<std::uint8_t> sector(plan.sector_size, 0);

    sector[0] = 0xEB;
    sector[1] = 0x3C;
    sector[2] = 0x90;
    put_fixed_ascii(sector.data() + 3, 8, "BOOTEABL", 0x20);
    put_le16(sector.data() + 11,
             static_cast<std::uint16_t>(plan.sector_size));
    sector[13] = static_cast<std::uint8_t>(plan.sectors_per_cluster);
    put_le16(sector.data() + 14,
             static_cast<std::uint16_t>(plan.reserved_sectors));
    sector[16] = static_cast<std::uint8_t>(plan.fat_count);
    put_le16(sector.data() + 17,
             static_cast<std::uint16_t>(plan.root_entries));
    const std::uint16_t total16 =
        plan.total_sectors <= 0xFFFFu
            ? static_cast<std::uint16_t>(plan.total_sectors)
            : 0;
    put_le16(sector.data() + 19, total16);
    sector[21] = 0xF8;
    const std::uint16_t fat16 =
        plan.fs == FileSystemKind::Fat16 && plan.fat_sectors <= 0xFFFFu
            ? static_cast<std::uint16_t>(plan.fat_sectors)
            : 0;
    put_le16(sector.data() + 22, fat16);
    put_le16(sector.data() + 24, 63);
    put_le16(sector.data() + 26, 255);
    put_le32(sector.data() + 28,
             static_cast<std::uint32_t>(plan.partition_first_lba));
    put_le32(sector.data() + 32,
             total16 == 0 ? static_cast<std::uint32_t>(plan.total_sectors) : 0);

    if (plan.fs == FileSystemKind::Fat16) {
        sector[36] = 0x80;
        sector[37] = 0;
        sector[38] = 0x29;
        put_le32(sector.data() + 39, kVolumeId);
        put_fixed_ascii(sector.data() + 43, 11, volume_label, 0x20);
        put_fixed_ascii(sector.data() + 54, 8, "FAT16", 0x20);
    } else {
        put_le32(sector.data() + 36, plan.fat_sectors);
        put_le16(sector.data() + 40, 0);
        put_le16(sector.data() + 42, 0);
        put_le32(sector.data() + 44, kRootCluster);
        put_le16(sector.data() + 48, 1);
        put_le16(sector.data() + 50, 6);
        sector[64] = 0x80;
        sector[65] = 0;
        sector[66] = 0x29;
        put_le32(sector.data() + 67, kVolumeId);
        put_fixed_ascii(sector.data() + 71, 11, volume_label, 0x20);
        put_fixed_ascii(sector.data() + 82, 8, "FAT32", 0x20);
    }

    sector[510] = 0x55;
    sector[511] = 0xAA;
    return sector;
}

std::vector<std::uint8_t> make_fs_info(const FatVolumePlan& plan,
                                       std::uint32_t free_clusters,
                                       std::uint32_t next_free) {
    std::vector<std::uint8_t> sector(plan.sector_size, 0);
    put_le32(sector.data() + 0, 0x41615252u);
    put_le32(sector.data() + 484, 0x61417272u);
    put_le32(sector.data() + 488, free_clusters);
    put_le32(sector.data() + 492, next_free);
    put_le32(sector.data() + 508, 0xAA550000u);
    return sector;
}

void set_fat_entry(std::vector<std::uint8_t>& fat, FileSystemKind fs,
                   std::uint32_t cluster, std::uint32_t value) {
    if (fs == FileSystemKind::Fat16) {
        const std::size_t offset = static_cast<std::size_t>(cluster) * 2;
        if (offset + 2 <= fat.size()) {
            put_le16(fat.data() + offset, static_cast<std::uint16_t>(value));
        }
    } else {
        const std::size_t offset = static_cast<std::size_t>(cluster) * 4;
        if (offset + 4 <= fat.size()) {
            put_le32(fat.data() + offset, value & 0x0FFFFFFFu);
        }
    }
}

std::uint32_t end_of_chain(FileSystemKind fs) {
    return fs == FileSystemKind::Fat16 ? 0xFFFFu : 0x0FFFFFFFu;
}

bool write_bytes(const FatWriteSink& sink, std::uint64_t offset,
                 const void* data, std::size_t length, std::string& error) {
    if (length == 0) {
        return true;
    }
    return sink(offset, data, length, error);
}

bool write_directory(const BuildNode& directory, bool is_root,
                     const std::string& volume_label,
                     std::uint32_t parent_cluster, bool fat32,
                     const FatVolumePlan& plan, const FatWriteSink& sink,
                     std::string& error) {
    std::vector<std::uint8_t> bytes;
    if (!build_directory_bytes(directory, is_root, volume_label,
                               parent_cluster, fat32, plan, bytes, error)) {
        return false;
    }

    if (is_root && !fat32) {
        const std::uint64_t root_offset =
            static_cast<std::uint64_t>(plan.reserved_sectors +
                                       plan.fat_count * plan.fat_sectors) *
            plan.sector_size;
        return write_bytes(sink, root_offset, bytes.data(), bytes.size(),
                           error);
    }

    if (directory.clusters.empty()) {
        error = "Un directorio quedó sin clúster para escribir.";
        return false;
    }
    for (std::size_t index = 0; index < directory.clusters.size(); ++index) {
        const std::uint64_t offset =
            fat_cluster_offset(plan, directory.clusters[index]);
        const std::size_t chunk =
            std::min<std::size_t>(plan.cluster_bytes,
                                  bytes.size() - index * plan.cluster_bytes);
        if (!write_bytes(sink, offset, bytes.data() + index * plan.cluster_bytes,
                         chunk, error)) {
            return false;
        }
    }
    return true;
}

bool write_files(const BuildNode& directory, const FatVolumePlan& plan,
                 const FatWriteSink& sink, std::string& error) {
    for (const std::unique_ptr<BuildNode>& child : directory.children) {
        if (!child->directory) {
            std::uint64_t remaining = child->size_bytes;
            std::uint64_t source_offset = 0;
            std::vector<std::uint8_t> buffer(plan.cluster_bytes, 0);
            for (std::uint32_t cluster : child->clusters) {
                std::fill(buffer.begin(), buffer.end(), 0);
                const std::size_t take = static_cast<std::size_t>(
                    std::min<std::uint64_t>(remaining, plan.cluster_bytes));
                if (take != 0) {
                    if (!child->read ||
                        !child->read(source_offset, buffer.data(), take, error)) {
                        add_error(error,
                                  "No se pudo leer el archivo '" + child->name +
                                      "'.");
                        return false;
                    }
                }
                if (!write_bytes(sink, fat_cluster_offset(plan, cluster),
                                 buffer.data(), buffer.size(), error)) {
                    return false;
                }
                remaining -= take;
                source_offset += take;
            }
            if (remaining != 0) {
                error = "El archivo '" + child->name + "' quedó incompleto.";
                return false;
            }
        }
        if (child->directory && !write_files(*child, plan, sink, error)) {
            return false;
        }
    }
    return true;
}

bool write_tree(const BuildNode& root, const std::string& volume_label,
                const FatVolumePlan& plan, const FatWriteSink& sink,
                std::string& error) {
    const bool fat32 = plan.fs == FileSystemKind::Fat32;
    if (!write_directory(root, true, volume_label, 0, fat32, plan, sink,
                         error)) {
        return false;
    }
    for (const std::unique_ptr<BuildNode>& child : root.children) {
        if (child->directory &&
            !write_directory(*child, false, volume_label, root.first_cluster,
                             fat32, plan, sink, error)) {
            return false;
        }
    }
    for (const std::unique_ptr<BuildNode>& child : root.children) {
        if (!child->directory) {
            continue;
        }
        std::vector<const BuildNode*> stack{child.get()};
        while (!stack.empty()) {
            const BuildNode* current = stack.back();
            stack.pop_back();
            for (const std::unique_ptr<BuildNode>& grandchild :
                 current->children) {
                if (!grandchild->directory) {
                    continue;
                }
                if (!write_directory(*grandchild, false, volume_label,
                                     current->first_cluster, fat32, plan, sink,
                                     error)) {
                    return false;
                }
                stack.push_back(grandchild.get());
            }
        }
    }
    return write_files(root, plan, sink, error);
}

} // namespace

std::uint64_t fat_cluster_offset(const FatVolumePlan& plan,
                                 std::uint32_t cluster) {
    if (cluster < 2) {
        return 0;
    }
    return (plan.data_start_sector +
            static_cast<std::uint64_t>(cluster - 2) * plan.sectors_per_cluster) *
           plan.sector_size;
}

FatVolumePlan plan_fat_volume(const FatVolumeSpec& spec) {
    FatVolumePlan plan;
    plan.fs = spec.fs;
    plan.sector_size = spec.sector_size;
    plan.partition_first_lba = spec.partition_first_lba;

    if (spec.sector_size != 512 && spec.sector_size != 4096) {
        plan.error = "El sector lógico debe ser 512 o 4096.";
        return plan;
    }
    if (spec.volume_bytes == 0 ||
        spec.volume_bytes % spec.sector_size != 0) {
        plan.error = "El volumen no es múltiplo del sector lógico.";
        return plan;
    }
    plan.total_sectors = spec.volume_bytes / spec.sector_size;
    plan.reserved_sectors =
        spec.fs == FileSystemKind::Fat32 ? kReservedFat32 : kReservedFat16;
    plan.root_entries =
        spec.fs == FileSystemKind::Fat16 ? spec.root_entries : 0;
    if (spec.fs == FileSystemKind::Fat16 && plan.root_entries == 0) {
        plan.error = "FAT16 necesita un directorio raíz fijo.";
        return plan;
    }
    plan.root_dir_sectors =
        spec.fs == FileSystemKind::Fat16
            ? static_cast<std::uint32_t>(
                  (static_cast<std::uint64_t>(plan.root_entries) * 32 +
                   spec.sector_size - 1) /
                  spec.sector_size)
            : 0;
    plan.fat_count = kFatCount;

    const std::uint64_t reserved_and_root =
        plan.reserved_sectors + plan.root_dir_sectors;
    if (plan.total_sectors <= reserved_and_root + 2) {
        plan.error = "El volumen es demasiado pequeño para FAT.";
        return plan;
    }

    const std::uint32_t minimum_cluster =
        std::max<std::uint32_t>(kMinClusterBytes, spec.sector_size);
    std::vector<std::uint32_t> candidates;
    if (spec.cluster_bytes != 0) {
        candidates.push_back(spec.cluster_bytes);
    } else {
        for (std::uint32_t cluster = minimum_cluster;
             cluster <= kMaxClusterBytes; cluster <<= 1) {
            candidates.push_back(cluster);
        }
    }

    for (std::uint32_t cluster_bytes : candidates) {
        if (cluster_bytes < minimum_cluster ||
            cluster_bytes > kMaxClusterBytes ||
            (cluster_bytes & (cluster_bytes - 1)) != 0 ||
            cluster_bytes % spec.sector_size != 0) {
            continue;
        }
        const std::uint32_t sectors_per_cluster =
            cluster_bytes / spec.sector_size;
        const std::uint32_t entry_bytes =
            spec.fs == FileSystemKind::Fat16 ? 2u : 4u;

        std::uint32_t fat_sectors = 1;
        bool solved = false;
        for (int pass = 0; pass < 64; ++pass) {
            if (plan.total_sectors <=
                reserved_and_root + 2ull * fat_sectors) {
                break;
            }
            const std::uint64_t data_sectors =
                plan.total_sectors - reserved_and_root -
                2ull * fat_sectors;
            const std::uint64_t clusters = data_sectors / sectors_per_cluster;
            const std::uint64_t fat_bytes =
                (clusters + 2) * static_cast<std::uint64_t>(entry_bytes);
            const std::uint64_t needed =
                (fat_bytes + spec.sector_size - 1) / spec.sector_size;
            if (needed <= fat_sectors) {
                solved = true;
                break;
            }
            if (needed > 0xFFFFFFFFull) {
                break;
            }
            fat_sectors = static_cast<std::uint32_t>(needed);
        }
        if (!solved) {
            continue;
        }
        if (spec.fs == FileSystemKind::Fat16 && fat_sectors > 0xFFFFu) {
            continue;
        }
        if (plan.total_sectors <=
            reserved_and_root + 2ull * fat_sectors) {
            continue;
        }
        const std::uint64_t data_sectors =
            plan.total_sectors - reserved_and_root - 2ull * fat_sectors;
        const std::uint64_t clusters = data_sectors / sectors_per_cluster;
        if (clusters > 0xFFFFFFFFull) {
            continue;
        }
        if (spec.fs == FileSystemKind::Fat16 &&
            (clusters < kFat16MinClusters || clusters > kFat16MaxClusters)) {
            continue;
        }
        if (spec.fs == FileSystemKind::Fat32 &&
            (clusters < kFat32MinClusters || clusters > kFat32MaxClusters)) {
            continue;
        }

        plan.sectors_per_cluster = sectors_per_cluster;
        plan.cluster_bytes = cluster_bytes;
        plan.fat_sectors = fat_sectors;
        plan.cluster_count = static_cast<std::uint32_t>(clusters);
        plan.data_start_sector = reserved_and_root + 2ull * fat_sectors;
        plan.ok = true;
        return plan;
    }

    if (spec.fs == FileSystemKind::Fat16) {
        plan.error = "El volumen no entra en FAT16; elegí FAT32.";
    } else if (spec.cluster_bytes != 0) {
        plan.error = "El clúster elegido no entra en FAT32.";
    } else {
        plan.error = "El volumen no entra en FAT32.";
    }
    return plan;
}

bool validate_fat_label(const std::string& label, std::string& error) {
    if (label.empty() || label.size() > kMaxVolumeLabelLength) {
        error = "La etiqueta debe tener entre 1 y 11 caracteres.";
        return false;
    }
    if (label.front() == ' ') {
        error = "La etiqueta no puede empezar con un espacio.";
        return false;
    }
    for (char character : label) {
        if (!is_name_character(character) ||
            (character >= 'a' && character <= 'z')) {
            error = "La etiqueta debe usar ASCII imprimible en mayúsculas.";
            return false;
        }
    }
    return true;
}

bool write_fat_volume(const FatVolumePlan& plan, const std::string& volume_label,
                      const std::vector<FatInputFile>& files,
                      const FatWriteSink& sink, std::string& error) {
    error.clear();
    if (!plan.ok) {
        error = plan.error.empty() ? "La geometría FAT no es válida."
                                   : plan.error;
        return false;
    }
    if (sink == nullptr) {
        error = "No hay destino para escribir el volumen FAT.";
        return false;
    }
    if (!validate_fat_label(volume_label, error)) {
        return false;
    }

    BuildNode root;
    root.name.clear();
    root.directory = true;
    std::string tree_error;
    for (const FatInputFile& file : files) {
        std::vector<std::string> parts;
        if (!validate_path(file.path, parts, tree_error) ||
            !insert_file(root, parts, file.size_bytes, file.read, tree_error)) {
            error = tree_error;
            return false;
        }
    }

    sort_children(root);
    if (!assign_short_names(root, volume_label, tree_error)) {
        error = tree_error;
        return false;
    }

    const bool fat32 = plan.fs == FileSystemKind::Fat32;
    std::uint32_t next_cluster = 2;
    if (fat32) {
        root.first_cluster = kRootCluster;
        const std::size_t root_clusters =
            directory_cluster_count(root, true, volume_label, plan);
        if (!allocate_clusters(root_clusters, plan, next_cluster, root.clusters,
                               tree_error)) {
            error = tree_error;
            return false;
        }
        if (root.clusters.empty()) {
            error = "El directorio raíz quedó sin clústeres.";
            return false;
        }
    } else {
        root.first_cluster = 0;
    }

    if (!allocate_directories(root, true, plan, volume_label, next_cluster,
                              tree_error) ||
        !allocate_files(root, plan, next_cluster, tree_error)) {
        error = tree_error;
        return false;
    }

    // La FAT se arma después de asignar todas las cadenas.
    const std::uint64_t fat_bytes =
        static_cast<std::uint64_t>(plan.fat_sectors) * plan.sector_size;
    std::vector<std::uint8_t> fat(static_cast<std::size_t>(fat_bytes), 0);
    const std::uint32_t eoc = end_of_chain(plan.fs);
    if (fat32) {
        set_fat_entry(fat, plan.fs, 0, 0x0FFFFFF8u);
        set_fat_entry(fat, plan.fs, 1, eoc);
    } else {
        set_fat_entry(fat, plan.fs, 0, 0xFFF8u);
        set_fat_entry(fat, plan.fs, 1, eoc);
    }

    std::size_t used_clusters = 0;
    const auto mark_chain = [&](const std::vector<std::uint32_t>& chain) {
        for (std::size_t index = 0; index < chain.size(); ++index) {
            set_fat_entry(fat, plan.fs, chain[index],
                          index + 1 == chain.size() ? eoc : chain[index + 1]);
            ++used_clusters;
        }
    };
    if (fat32) {
        mark_chain(root.clusters);
    }

    const auto mark_directories = [&](const BuildNode& node,
                                      const auto& self) -> void {
        for (const std::unique_ptr<BuildNode>& child : node.children) {
            if (child->directory) {
                mark_chain(child->clusters);
                self(*child, self);
            }
        }
    };
    mark_directories(root, mark_directories);

    const auto mark_files = [&](const BuildNode& node, const auto& self) -> void {
        for (const std::unique_ptr<BuildNode>& child : node.children) {
            if (!child->directory) {
                mark_chain(child->clusters);
            } else {
                self(*child, self);
            }
        }
    };
    mark_files(root, mark_files);

    if (used_clusters > plan.cluster_count) {
        error = "El contenido usa más clústeres que el volumen.";
        return false;
    }

    const std::vector<std::uint8_t> boot =
        make_boot_sector(plan, volume_label);
    const std::uint32_t free_clusters =
        plan.cluster_count - static_cast<std::uint32_t>(used_clusters);
    std::vector<std::uint8_t> fsinfo;
    if (fat32) {
        const std::uint32_t next_free =
            next_cluster <= plan.cluster_count + 1 ? next_cluster : 0xFFFFFFFFu;
        fsinfo = make_fs_info(plan, free_clusters, next_free);
    }

    const std::uint64_t fat1_offset =
        static_cast<std::uint64_t>(plan.reserved_sectors) * plan.sector_size;
    const std::uint64_t fat2_offset =
        fat1_offset + fat_bytes;

    if (!write_bytes(sink, 0, boot.data(), boot.size(), error)) {
        return false;
    }
    if (fat32) {
        if (!write_bytes(sink, plan.sector_size, fsinfo.data(), fsinfo.size(),
                         error) ||
            !write_bytes(sink, 6ull * plan.sector_size, boot.data(),
                         boot.size(), error) ||
            !write_bytes(sink, 7ull * plan.sector_size, fsinfo.data(),
                         fsinfo.size(), error)) {
            return false;
        }
    } else {
        // Copia informativa del boot sector en el sector 6. La FAT16 no exige
        // FSInfo, así que no se escribe.
        if (plan.total_sectors > 6 &&
            !write_bytes(sink, 6ull * plan.sector_size, boot.data(),
                         boot.size(), error)) {
            return false;
        }
    }
    if (!write_bytes(sink, fat1_offset, fat.data(), fat.size(), error) ||
        !write_bytes(sink, fat2_offset, fat.data(), fat.size(), error)) {
        return false;
    }
    if (!write_tree(root, volume_label, plan, sink, error)) {
        return false;
    }

    return true;
}

} // namespace booteable
