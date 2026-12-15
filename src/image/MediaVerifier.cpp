#include "image/MediaVerifier.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <functional>
#include <set>
#include <vector>

#include "core/Bytes.hpp"
#include "core/Crc32.hpp"
#include "core/Sha256.hpp"
#include "image/GptWriter.hpp"
#include "image/ImageFile.hpp"
#include "image/ImageVerifier.hpp"
#include "partition/MbrWriter.hpp"

namespace booteable {
namespace {

constexpr std::uint64_t kGptEntriesBytes = 128ull * 128ull;
constexpr std::size_t kHashChunk = 1024 * 1024;
constexpr std::uint32_t kEndOfChain16 = 0xFFFFu;
constexpr std::uint32_t kEndOfChain32 = 0x0FFFFFFFu;

bool fail(std::string& error, const std::string& region,
          const std::string& message) {
    error = region + ": " + message;
    return false;
}

bool all_zero(const std::uint8_t* data, std::size_t size) {
    for (std::size_t index = 0; index < size; ++index) {
        if (data[index] != 0) {
            return false;
        }
    }
    return true;
}

bool read_bytes(ImageFile& file, std::uint64_t offset, std::uint8_t* data,
                std::size_t length, std::string& error,
                const std::string& region) {
    std::string read_error;
    if (!file.read_at(offset, data, length, read_error)) {
        error = region + ": " + read_error;
        return false;
    }
    return true;
}

bool read_vector(ImageFile& file, std::uint64_t offset, std::size_t length,
                 std::vector<std::uint8_t>& out, std::string& error,
                 const std::string& region) {
    out.assign(length, 0);
    return read_bytes(file, offset, out.data(), out.size(), error, region);
}

std::string hash_region(ImageFile& file, std::uint64_t offset,
                        std::uint64_t length, std::string& error) {
    Sha256 hash;
    std::vector<std::uint8_t> chunk(static_cast<std::size_t>(
        length < kHashChunk ? length : kHashChunk));
    std::uint64_t remaining = length;
    std::uint64_t position = offset;
    while (remaining > 0) {
        const std::size_t take = static_cast<std::size_t>(
            std::min<std::uint64_t>(remaining, chunk.size()));
        if (!read_bytes(file, position, chunk.data(), take, error,
                        "Manifiesto")) {
            return {};
        }
        hash.update(chunk.data(), take);
        position += take;
        remaining -= take;
    }
    return hash.finish_hex();
}

std::string trim_spaces(const std::string& text) {
    std::string result = text;
    while (!result.empty() && result.back() == ' ') {
        result.pop_back();
    }
    return result;
}

std::string short_display(const std::uint8_t* entry) {
    std::string base(reinterpret_cast<const char*>(entry), 8);
    std::string extension(reinterpret_cast<const char*>(entry) + 8, 3);
    const std::uint8_t nt_reserved = entry[12];
    if ((nt_reserved & 0x08u) != 0) {
        for (char& character : base) {
            if (character >= 'A' && character <= 'Z') {
                character = static_cast<char>(character - 'A' + 'a');
            }
        }
    }
    if ((nt_reserved & 0x10u) != 0) {
        for (char& character : extension) {
            if (character >= 'A' && character <= 'Z') {
                character = static_cast<char>(character - 'A' + 'a');
            }
        }
    }
    base = trim_spaces(base);
    extension = trim_spaces(extension);
    return extension.empty() ? base : base + "." + extension;
}

std::uint8_t lfn_checksum(const std::uint8_t* short_name) {
    std::uint8_t sum = 0;
    for (std::size_t index = 0; index < 11; ++index) {
        sum = static_cast<std::uint8_t>(((sum & 1u) << 7) + (sum >> 1) +
                                        short_name[index]);
    }
    return sum;
}

struct LfnPart {
    std::uint8_t sequence = 0;
    bool last = false;
    std::uint8_t checksum = 0;
    std::string text;
};

bool decode_lfn_part(const std::uint8_t* entry, LfnPart& out,
                     std::string& why) {
    out.sequence = static_cast<std::uint8_t>(entry[0] & 0x1F);
    out.last = (entry[0] & 0x40) != 0;
    out.checksum = entry[13];
    out.text.clear();

    if (out.sequence == 0 || (entry[12] != 0) || entry[26] != 0 ||
        entry[27] != 0) {
        why = "una entrada de nombre largo tiene campos reservados no nulos";
        return false;
    }

    bool terminated = false;
    for (std::size_t index = 0; index < 13; ++index) {
        std::size_t offset = 0;
        if (index < 5) {
            offset = 1 + index * 2;
        } else if (index < 11) {
            offset = 14 + (index - 5) * 2;
        } else {
            offset = 28 + (index - 11) * 2;
        }
        const std::uint16_t value = read_le16(entry + offset);
        if (value == 0xFFFF) {
            if (!terminated) {
                continue;
            }
            continue;
        }
        if (value == 0) {
            terminated = true;
            continue;
        }
        if (terminated) {
            why = "un nombre largo tiene caracteres después del terminador";
            return false;
        }
        if (value > 0x7E || value < 0x20) {
            why = "un nombre largo usa caracteres no ASCII";
            return false;
        }
        out.text.push_back(static_cast<char>(value));
    }
    return true;
}

bool assemble_lfn(std::vector<LfnPart>& parts,
                  const std::uint8_t* short_name, std::string& out,
                  std::string& why) {
    if (parts.empty()) {
        out = short_display(short_name);
        return true;
    }

    const std::uint8_t checksum = lfn_checksum(short_name);
    std::sort(parts.begin(), parts.end(), [](const LfnPart& left,
                                             const LfnPart& right) {
        return left.sequence < right.sequence;
    });

    std::string name;
    for (std::size_t index = 0; index < parts.size(); ++index) {
        const LfnPart& part = parts[index];
        if (part.sequence != index + 1) {
            why = "la secuencia de nombres largos tiene un hueco";
            return false;
        }
        if (part.checksum != checksum) {
            why = "el checksum del nombre largo no coincide";
            return false;
        }
        if (part.last != (index + 1 == parts.size())) {
            why = "el último tramo del nombre largo no está marcado";
            return false;
        }
        name += part.text;
    }
    parts.clear();
    if (name.empty()) {
        why = "el nombre largo quedó vacío";
        return false;
    }
    out = name;
    return true;
}

struct Bpb {
    FileSystemKind fs = FileSystemKind::Fat32;
    std::uint32_t sector_size = 512;
    std::uint32_t sectors_per_cluster = 1;
    std::uint32_t cluster_bytes = 512;
    std::uint32_t reserved_sectors = 0;
    std::uint32_t fat_count = 0;
    std::uint32_t root_entries = 0;
    std::uint32_t root_dir_sectors = 0;
    std::uint32_t fat_sectors = 0;
    std::uint64_t total_sectors = 0;
    std::uint64_t data_start_sector = 0;
    std::uint32_t cluster_count = 0;
    std::uint32_t root_cluster = 0;
    std::uint64_t partition_first_lba = 0;
    std::string volume_label;
};

bool parse_bpb(const std::uint8_t* sector, std::uint32_t sector_size,
               std::uint64_t partition_sectors,
               std::uint64_t partition_first_lba, Bpb& out,
               std::string& why) {
    if (sector[510] != 0x55 || sector[511] != 0xAA) {
        why = "el BPB no tiene la firma 0x55AA";
        return false;
    }
    const std::uint16_t bytes_per_sector = read_le16(sector + 11);
    if (bytes_per_sector != sector_size) {
        why = "el BPB no coincide con el sector lógico";
        return false;
    }
    const std::uint8_t spc = sector[13];
    if (spc == 0 || spc > 128 || (spc & (spc - 1)) != 0) {
        why = "los sectores por clúster no son una potencia de dos válida";
        return false;
    }

    out.sector_size = sector_size;
    out.sectors_per_cluster = spc;
    out.cluster_bytes = static_cast<std::uint32_t>(spc) * sector_size;
    out.reserved_sectors = read_le16(sector + 14);
    out.fat_count = sector[16];
    out.root_entries = read_le16(sector + 17);
    const std::uint16_t total16 = read_le16(sector + 19);
    const std::uint32_t total32 = read_le32(sector + 32);
    out.total_sectors = total16 != 0 ? total16 : total32;

    if (out.reserved_sectors == 0) {
        why = "el BPB no reserva sectores";
        return false;
    }
    if (out.fat_count != 2) {
        why = "el medio no tiene dos copias de la FAT";
        return false;
    }
    if (out.total_sectors != partition_sectors) {
        why = "el BPB no cubre la partición completa";
        return false;
    }
    if (sector[21] != 0xF8) {
        why = "el descriptor de medio del BPB no es 0xF8";
        return false;
    }

    out.fs = out.root_entries == 0 ? FileSystemKind::Fat32
                                   : FileSystemKind::Fat16;
    out.fat_sectors = out.fs == FileSystemKind::Fat32
                          ? read_le32(sector + 36)
                          : read_le16(sector + 22);
    if (out.fat_sectors == 0) {
        why = "el BPB no declara el tamaño de la FAT";
        return false;
    }
    out.root_dir_sectors =
        out.fs == FileSystemKind::Fat16
            ? static_cast<std::uint32_t>(
                  (static_cast<std::uint64_t>(out.root_entries) * 32 +
                   sector_size - 1) /
                  sector_size)
            : 0;
    out.data_start_sector = out.reserved_sectors +
                            static_cast<std::uint64_t>(out.fat_count) *
                                out.fat_sectors +
                            out.root_dir_sectors;
    if (out.data_start_sector >= out.total_sectors) {
        why = "la FAT y el directorio raíz no caben en la partición";
        return false;
    }
    out.cluster_count = static_cast<std::uint32_t>(
        (out.total_sectors - out.data_start_sector) / spc);
    if (out.fs == FileSystemKind::Fat16 &&
        (out.cluster_count < kFat16MinClusters ||
         out.cluster_count > kFat16MaxClusters)) {
        why = "la cantidad de clústeres no es válida para FAT16";
        return false;
    }
    if (out.fs == FileSystemKind::Fat32 &&
        (out.cluster_count < kFat32MinClusters ||
         out.cluster_count > kFat32MaxClusters)) {
        why = "la cantidad de clústeres no es válida para FAT32";
        return false;
    }

    if (out.fs == FileSystemKind::Fat32) {
        out.root_cluster = read_le32(sector + 44);
        if (out.root_cluster < 2 ||
            out.root_cluster > out.cluster_count + 1) {
            why = "el clúster raíz de FAT32 está fuera de rango";
            return false;
        }
        if (read_le16(sector + 40) != 0 ||
            read_le16(sector + 42) != 0 ||
            read_le16(sector + 48) != 1 ||
            read_le16(sector + 50) != 6) {
            why = "los campos extendidos de FAT32 no son los esperados";
            return false;
        }
        const std::string type(
            reinterpret_cast<const char*>(sector + 82), 8);
        if (type != "FAT32   ") {
            why = "el tipo de sistema de archivos no es FAT32";
            return false;
        }
        out.volume_label =
            trim_spaces(std::string(reinterpret_cast<const char*>(sector + 71),
                                    11));
    } else {
        out.root_cluster = 0;
        const std::string type(
            reinterpret_cast<const char*>(sector + 54), 8);
        if (type != "FAT16   ") {
            why = "el tipo de sistema de archivos no es FAT16";
            return false;
        }
        out.volume_label =
            trim_spaces(std::string(reinterpret_cast<const char*>(sector + 43),
                                    11));
    }

    if (partition_first_lba <= 0xFFFFFFFFull &&
        read_le32(sector + 28) !=
            static_cast<std::uint32_t>(partition_first_lba)) {
        why = "los sectores ocultos del BPB no coinciden con la partición";
        return false;
    }
    out.partition_first_lba = partition_first_lba;
    return true;
}

struct FileRecord {
    std::string path;
    std::uint64_t size_bytes = 0;
    std::string sha256;
};

bool same_files(const std::vector<FileRecord>& actual,
                const std::vector<MediaFile>& expected, std::string& why) {
    if (actual.size() != expected.size()) {
        why = "la cantidad de archivos no coincide";
        return false;
    }
    std::vector<FileRecord> sorted_actual = actual;
    std::vector<MediaFile> sorted_expected = expected;
    std::sort(sorted_actual.begin(), sorted_actual.end(),
              [](const FileRecord& left, const FileRecord& right) {
                  return left.path < right.path;
              });
    std::sort(sorted_expected.begin(), sorted_expected.end(),
              [](const MediaFile& left, const MediaFile& right) {
                  return left.path < right.path;
              });
    for (std::size_t index = 0; index < actual.size(); ++index) {
        const FileRecord& left = sorted_actual[index];
        const MediaFile& right = sorted_expected[index];
        if (left.path != right.path) {
            why = "falta el archivo '" + right.path + "' o sobra '" +
                  left.path + "'";
            return false;
        }
        if (left.size_bytes != right.size_bytes) {
            why = "el tamaño de '" + right.path + "' no coincide";
            return false;
        }
        if (!right.sha256.empty() && left.sha256 != right.sha256) {
            why = "el SHA-256 de '" + right.path + "' no coincide";
            return false;
        }
    }
    return true;
}

} // namespace

bool MediaVerifier::verify(const std::filesystem::path& image,
                           const std::vector<MediaFile>& expected_files,
                           const std::string& expected_label,
                           ImageManifest& out, std::string& error) const {
    error.clear();
    out = ImageManifest{};

    ImageFile file;
    if (!file.open_read(image, error)) {
        return false;
    }
    const std::uint64_t file_bytes = file.size();
    if (file_bytes < 1024) {
        return fail(error, "Medio", "el archivo es demasiado pequeño.");
    }

    std::vector<std::uint8_t> mbr512(512, 0);
    if (!read_bytes(file, 0, mbr512.data(), mbr512.size(), error, "MBR")) {
        return false;
    }
    if (mbr512[510] != 0x55 || mbr512[511] != 0xAA) {
        return fail(error, "MBR", "falta la firma 0x55AA.");
    }

    // --- Detección de esquema y sector lógico -------------------------------
    std::uint32_t sector_size = 0;
    bool gpt = false;
    std::uint8_t signature[8] = {};
    if (read_bytes(file, 512, signature, sizeof(signature), error, "GPT") &&
        std::memcmp(signature, "EFI PART", 8) == 0) {
        gpt = true;
        sector_size = 512;
    } else if (file_bytes >= 4096 + 8) {
        if (!read_bytes(file, 4096, signature, sizeof(signature), error,
                        "GPT")) {
            return false;
        }
        if (std::memcmp(signature, "EFI PART", 8) == 0) {
            gpt = true;
            sector_size = 4096;
        }
    }

    PartitionScheme scheme = PartitionScheme::Mbr;
    std::uint64_t partition_first_lba = 0;
    std::uint64_t partition_sector_count = 0;
    std::uint64_t total_sectors = 0;
    std::uint64_t entry_sectors = 0;
    std::uint64_t backup_entries_lba = 0;
    std::uint64_t backup_header_lba = 0;
    std::uint32_t mbr_type = 0;
    bool mbr_active = false;

    if (gpt) {
        scheme = PartitionScheme::Gpt;
        if (file_bytes % sector_size != 0) {
            return fail(error, "Medio",
                        "el tamaño no es múltiplo del sector lógico.");
        }
        total_sectors = file_bytes / sector_size;
        entry_sectors = (kGptEntriesBytes + sector_size - 1) / sector_size;
        if (total_sectors <= 2 + 2 * entry_sectors) {
            return fail(error, "GPT", "el medio es demasiado pequeño.");
        }
        backup_header_lba = total_sectors - 1;
        backup_entries_lba = total_sectors - 1 - entry_sectors;

        const std::uint8_t* entry = mbr512.data() + 446;
        if (entry[4] != 0xEE || read_le32(entry + 8) != 1) {
            return fail(error, "MBR",
                        "no hay una entrada protectora tipo 0xEE.");
        }
        if (!all_zero(mbr512.data() + 462, 510 - 462)) {
            return fail(error, "MBR", "hay entradas de partición extra.");
        }

        std::vector<std::uint8_t> header_sector;
        if (!read_vector(file, sector_size, sector_size, header_sector, error,
                         "GPT primaria")) {
            return false;
        }
        GptHeaderInfo primary;
        if (!parse_gpt_header(header_sector.data(), sector_size, primary,
                              error)) {
            return false;
        }
        if (primary.current_lba != 1 ||
            primary.backup_lba != total_sectors - 1 ||
            primary.first_usable_lba != 2 + entry_sectors ||
            primary.last_usable_lba != total_sectors - 2 - entry_sectors ||
            primary.entries_lba != 2) {
            return fail(error, "GPT primaria",
                        "los LBA de la cabecera no son los esperados.");
        }

        std::vector<std::uint8_t> entries;
        if (!read_vector(file, 2ull * sector_size,
                         static_cast<std::size_t>(primary.entry_count) *
                             primary.entry_size,
                         entries, error, "GPT primaria")) {
            return false;
        }
        if (!gpt_entries_crc_ok(entries.data(), entries.size(),
                                primary.entries_crc32)) {
            return fail(error, "GPT primaria",
                        "el CRC32 de las entradas no coincide.");
        }
        if (!all_zero(entries.data() + 128, entries.size() - 128)) {
            return fail(error, "GPT primaria",
                        "hay más de una entrada de partición.");
        }

        Guid type_guid;
        Guid unique_guid;
        std::memcpy(type_guid.bytes, entries.data(), 16);
        std::memcpy(unique_guid.bytes, entries.data() + 16, 16);
        partition_first_lba = read_le64(entries.data() + 32);
        const std::uint64_t partition_last_lba = read_le64(entries.data() + 40);
        if (std::memcmp(type_guid.bytes, esp_type_guid().bytes, 16) != 0) {
            return fail(error, "GPT primaria", "la entrada 0 no es una ESP.");
        }
        if (guid_is_zero(unique_guid)) {
            return fail(error, "GPT primaria", "la ESP no tiene GUID único.");
        }
        if (read_le64(entries.data() + 48) != 0) {
            return fail(error, "GPT primaria",
                        "la ESP tiene atributos inesperados.");
        }
        if (partition_last_lba < partition_first_lba ||
            partition_last_lba > primary.last_usable_lba) {
            return fail(error, "GPT primaria",
                        "los límites de la ESP se salen de la GPT.");
        }
        partition_sector_count =
            partition_last_lba - partition_first_lba + 1;
        const std::uint64_t alignment = kMediaAlignmentBytes / sector_size;
        if (alignment == 0 || partition_first_lba % alignment != 0) {
            return fail(error, "GPT primaria",
                        "la ESP no está alineada a 1 MiB.");
        }
        if (partition_sector_count == 0) {
            return fail(error, "GPT primaria", "la ESP está vacía.");
        }

        std::vector<std::uint8_t> backup_entries;
        if (!read_vector(file, backup_entries_lba * sector_size,
                         entries.size(), backup_entries, error,
                         "GPT de respaldo")) {
            return false;
        }
        if (backup_entries != entries) {
            return fail(error, "GPT de respaldo",
                        "las entradas no coinciden con las primarias.");
        }
        std::vector<std::uint8_t> backup_header_sector;
        if (!read_vector(file, backup_header_lba * sector_size, sector_size,
                         backup_header_sector, error, "GPT de respaldo")) {
            return false;
        }
        GptHeaderInfo backup;
        if (!parse_gpt_header(backup_header_sector.data(), sector_size, backup,
                              error)) {
            return false;
        }
        if (backup.current_lba != backup_header_lba ||
            backup.backup_lba != 1 ||
            backup.entries_lba != backup_entries_lba ||
            backup.first_usable_lba != primary.first_usable_lba ||
            backup.last_usable_lba != primary.last_usable_lba ||
            backup.entry_count != primary.entry_count ||
            backup.entry_size != primary.entry_size ||
            backup.entries_crc32 != primary.entries_crc32 ||
            std::memcmp(backup.disk_guid.bytes, primary.disk_guid.bytes, 16) !=
                0) {
            return fail(error, "GPT de respaldo",
                        "no es coherente con la primaria.");
        }
    } else {
        // MBR clásico: exactamente una entrada y una partición.
        MbrInfo mbr;
        if (!MbrWriter::parse(mbr512.data(), 512, mbr, error)) {
            return false;
        }
        if (mbr.partitions.size() != 1) {
            return fail(error, "MBR", "debe haber exactamente una partición.");
        }
        const MbrPartitionEntry& entry = mbr.partitions.front();
        partition_first_lba = entry.first_lba;
        partition_sector_count = entry.sector_count;
        mbr_type = entry.type;
        mbr_active = entry.active;
        if (partition_sector_count == 0) {
            return fail(error, "MBR", "la partición está vacía.");
        }

        for (std::uint32_t candidate : {512u, 4096u}) {
            if (file_bytes % candidate != 0) {
                continue;
            }
            const std::uint64_t candidate_total = file_bytes / candidate;
            if (partition_first_lba >= candidate_total ||
                partition_sector_count >
                    candidate_total - partition_first_lba) {
                continue;
            }
            std::vector<std::uint8_t> bpb_sector;
            std::string bpb_error;
            if (!read_vector(file, partition_first_lba * candidate, candidate,
                             bpb_sector, bpb_error, "BPB")) {
                continue;
            }
            if (read_le16(bpb_sector.data() + 11) == candidate &&
                bpb_sector[510] == 0x55 && bpb_sector[511] == 0xAA) {
                sector_size = candidate;
                break;
            }
        }
        if (sector_size == 0) {
            return fail(error, "MBR",
                        "no se pudo detectar el sector lógico desde el BPB.");
        }
        total_sectors = file_bytes / sector_size;
        if (partition_first_lba + partition_sector_count > total_sectors) {
            return fail(error, "MBR", "la partición se sale del medio.");
        }
        const std::uint64_t alignment = kMediaAlignmentBytes / sector_size;
        if (alignment == 0 || partition_first_lba % alignment != 0) {
            return fail(error, "MBR", "la partición no está alineada a 1 MiB.");
        }
        if (!mbr_active) {
            return fail(error, "MBR", "la partición de arranque no está activa.");
        }
        if (mbr_type != 0x0C && mbr_type != 0x0E) {
            return fail(error, "MBR",
                        "el tipo de partición no es FAT16/FAT32 LBA.");
        }
    }

    // --- BPB y FAT -----------------------------------------------------------
    const std::uint64_t partition_offset = partition_first_lba * sector_size;
    std::vector<std::uint8_t> bpb_sector;
    if (!read_vector(file, partition_offset, sector_size, bpb_sector, error,
                     "BPB")) {
        return false;
    }
    Bpb bpb;
    std::string bpb_error;
    if (!parse_bpb(bpb_sector.data(), sector_size, partition_sector_count,
                   partition_first_lba, bpb, bpb_error)) {
        error = "BPB: " + bpb_error;
        return false;
    }
    if (scheme == PartitionScheme::Gpt &&
        bpb.fs != FileSystemKind::Fat32) {
        return fail(error, "ESP", "la ESP de GPT debe ser FAT32.");
    }
    if (expected_label.empty()) {
        // La etiqueta leída se usa solo si el llamador no fija una.
    } else if (bpb.volume_label != expected_label) {
        return fail(error, "BPB", "la etiqueta del volumen no coincide.");
    }

    const std::uint64_t fat_bytes =
        static_cast<std::uint64_t>(bpb.fat_sectors) * sector_size;
    std::vector<std::uint8_t> fat1;
    std::vector<std::uint8_t> fat2;
    if (!read_vector(file, partition_offset +
                               bpb.reserved_sectors * sector_size,
                     static_cast<std::size_t>(fat_bytes), fat1, error,
                     "FAT") ||
        !read_vector(file,
                     partition_offset +
                         (bpb.reserved_sectors + bpb.fat_sectors) * sector_size,
                     static_cast<std::size_t>(fat_bytes), fat2, error, "FAT")) {
        return false;
    }
    if (fat1 != fat2) {
        return fail(error, "FAT", "las dos copias de la FAT no son idénticas.");
    }

    const std::uint32_t entry_bytes =
        bpb.fs == FileSystemKind::Fat16 ? 2u : 4u;
    const std::size_t fat_entries = fat1.size() / entry_bytes;
    const std::uint32_t last_cluster = bpb.cluster_count + 1;
    const std::uint32_t eoc = bpb.fs == FileSystemKind::Fat16
                                  ? kEndOfChain16
                                  : kEndOfChain32;

    const auto fat_value = [&](std::uint32_t cluster) -> std::uint32_t {
        if (bpb.fs == FileSystemKind::Fat16) {
            return read_le16(fat1.data() +
                             static_cast<std::size_t>(cluster) * 2);
        }
        return read_le32(fat1.data() +
                         static_cast<std::size_t>(cluster) * 4) &
               0x0FFFFFFFu;
    };

    if (bpb.fs == FileSystemKind::Fat16) {
        if (read_le16(fat1.data()) != 0xFFF8u ||
            read_le16(fat1.data() + 2) != 0xFFFFu) {
            return fail(error, "FAT", "las dos primeras entradas de FAT16 no son válidas.");
        }
    } else {
        for (std::size_t index = 0; index < fat_entries; ++index) {
            if ((read_le32(fat1.data() + index * 4) & 0xF0000000u) != 0) {
                return fail(error, "FAT",
                            "una entrada de FAT32 usa los bits reservados.");
            }
        }
        if (read_le32(fat1.data()) != 0x0FFFFFF8u ||
            read_le32(fat1.data() + 4) != kEndOfChain32) {
            return fail(error, "FAT", "las dos primeras entradas de FAT32 no son válidas.");
        }
    }

    // FSInfo de FAT32: firma y copia.
    if (bpb.fs == FileSystemKind::Fat32) {
        std::vector<std::uint8_t> fsinfo;
        std::vector<std::uint8_t> fsinfo_copy;
        if (!read_vector(file, partition_offset + sector_size, sector_size,
                         fsinfo, error, "FSInfo") ||
            !read_vector(file, partition_offset + 7ull * sector_size,
                         sector_size, fsinfo_copy, error, "FSInfo")) {
            return false;
        }
        if (fsinfo != fsinfo_copy) {
            return fail(error, "FSInfo", "la copia del FSInfo no coincide.");
        }
        if (read_le32(fsinfo.data()) != 0x41615252u ||
            read_le32(fsinfo.data() + 484) != 0x61417272u ||
            read_le32(fsinfo.data() + 508) != 0xAA550000u) {
            return fail(error, "FSInfo", "las firmas del FSInfo no son válidas.");
        }
        const std::uint32_t free_clusters = read_le32(fsinfo.data() + 488);
        const std::uint32_t next_free = read_le32(fsinfo.data() + 492);
        if (free_clusters > bpb.cluster_count ||
            (next_free != 0xFFFFFFFFu &&
             (next_free < 2 || next_free > bpb.cluster_count + 1))) {
            return fail(error, "FSInfo", "el FSInfo tiene valores fuera de rango.");
        }
    }

    const std::uint64_t cluster_bytes = bpb.cluster_bytes;
    const auto cluster_offset = [&](std::uint32_t cluster) -> std::uint64_t {
        return partition_offset +
               (bpb.data_start_sector +
                static_cast<std::uint64_t>(cluster - 2) *
                    bpb.sectors_per_cluster) *
                   sector_size;
    };

    std::vector<std::uint8_t> used(static_cast<std::size_t>(last_cluster) + 1,
                                   0);
    // Regiones de datos reales (archivos y directorios). El manifiesto no debe
    // cubrir el espacio libre del volumen: en una USB de 57 GB eso obligaba a
    // leer, hashear y escribir decenas de GB de ceros.
    std::vector<ImageRegion> data_regions;

    const auto walk_chain = [&](std::uint32_t start,
                                std::vector<std::uint32_t>& chain,
                                std::string& why) {
        chain.clear();
        // Un set por cadena, no un vector del tamaño del volumen: con 57 GB
        // y 512 B por clúster, el vector de 113 MB por archivo era el cuello
        // de botella de la verificación.
        std::set<std::uint32_t> local;
        std::uint32_t current = start;
        while (true) {
            if (current < 2 || current > last_cluster) {
                why = "la cadena apunta a un clúster fuera de rango";
                return false;
            }
            if (!local.insert(current).second) {
                why = "la cadena de clústeres tiene un ciclo";
                return false;
            }
            chain.push_back(current);

            const std::uint32_t next = fat_value(current);
            if (next == eoc) {
                return true;
            }
            if (next == 0) {
                why = "una cadena termina en un clúster libre";
                return false;
            }
            const std::uint32_t bad =
                bpb.fs == FileSystemKind::Fat16 ? 0xFFF7u : 0x0FFFFFF7u;
            if (next == bad || next < 2 || next > last_cluster) {
                why = "la FAT tiene un enlace inválido";
                return false;
            }
            current = next;
        }
    };

    const auto mark_chain = [&](const std::vector<std::uint32_t>& chain,
                                std::string& why) {
        std::uint32_t run_start = 0;
        std::uint32_t run_count = 0;
        const auto flush = [&] {
            if (run_count != 0) {
                data_regions.push_back(ImageRegion{
                    cluster_offset(run_start),
                    static_cast<std::uint64_t>(run_count) * cluster_bytes,
                    {}});
                run_count = 0;
            }
        };
        for (std::uint32_t cluster : chain) {
            if (cluster > last_cluster || used[cluster] != 0) {
                why = "dos archivos o directorios comparten un clúster";
                return false;
            }
            used[cluster] = 1;
            if (run_count != 0 && cluster == run_start + run_count) {
                ++run_count;
            } else {
                flush();
                run_start = cluster;
                run_count = 1;
            }
        }
        flush();
        return true;
    };

    const auto read_cluster = [&](std::uint32_t cluster,
                                  std::vector<std::uint8_t>& out,
                                  std::string& why) {
        out.assign(static_cast<std::size_t>(cluster_bytes), 0);
        if (!read_bytes(file, cluster_offset(cluster), out.data(), out.size(),
                        why, "FAT")) {
            return false;
        }
        return true;
    };

    std::vector<FileRecord> actual_files;
    std::set<std::string> seen_paths;

    const std::function<bool(std::uint32_t, const std::string&, bool,
                             std::uint32_t, std::string&)>
        verify_directory = [&](std::uint32_t start_cluster,
                               const std::string& path, bool is_root,
                               std::uint32_t parent_cluster,
                               std::string& why) -> bool {
        std::vector<std::uint8_t> bytes;
        if (is_root && bpb.fs == FileSystemKind::Fat16) {
            const std::uint64_t root_offset =
                partition_offset +
                (bpb.reserved_sectors +
                 static_cast<std::uint64_t>(bpb.fat_count) * bpb.fat_sectors) *
                    sector_size;
            const std::size_t root_bytes =
                static_cast<std::size_t>(bpb.root_entries) * 32;
            bytes.assign(root_bytes, 0);
            if (!read_bytes(file, root_offset, bytes.data(), bytes.size(), why,
                            "Directorio raíz")) {
                return false;
            }
        } else {
            std::vector<std::uint32_t> chain;
            if (!walk_chain(start_cluster, chain, why)) {
                return false;
            }
            if (!mark_chain(chain, why)) {
                return false;
            }
            for (std::uint32_t cluster : chain) {
                std::vector<std::uint8_t> cluster_data;
                if (!read_cluster(cluster, cluster_data, why)) {
                    return false;
                }
                bytes.insert(bytes.end(), cluster_data.begin(),
                             cluster_data.end());
            }
        }

        struct Entry {
            std::string path;
            std::string name;
            bool directory = false;
            std::uint32_t cluster = 0;
            std::uint32_t size = 0;
        };
        std::vector<Entry> entries;
        std::vector<LfnPart> pending_lfn;
        std::size_t labels = 0;
        bool ended = false;

        for (std::size_t offset = 0; offset + 32 <= bytes.size();
             offset += 32) {
            const std::uint8_t* entry = bytes.data() + offset;
            if (entry[0] == 0x00) {
                if (!all_zero(entry, bytes.size() - offset)) {
                    why = "hay datos después del final del directorio";
                    return false;
                }
                ended = true;
                break;
            }
            if (entry[0] == 0xE5) {
                why = "hay una entrada borrada en el directorio";
                return false;
            }

            const std::uint8_t attributes = entry[11];
            if ((attributes & 0x3Fu) == 0x0F) {
                LfnPart part;
                std::string part_error;
                if (!decode_lfn_part(entry, part, part_error)) {
                    why = part_error;
                    return false;
                }
                pending_lfn.push_back(part);
                continue;
            }

            // La entrada de etiqueta no tiene base/extensión: los 11 bytes son
            // el nombre completo, con relleno de espacios.
            if ((attributes & 0x3Fu) == 0x08) {
                if (!is_root) {
                    why = "la etiqueta de volumen no está en el directorio raíz";
                    return false;
                }
                if (!pending_lfn.empty()) {
                    why = "la etiqueta de volumen no puede tener nombre largo";
                    return false;
                }
                ++labels;
                const std::string label = trim_spaces(
                    std::string(reinterpret_cast<const char*>(entry), 11));
                if (label != bpb.volume_label) {
                    why = "la etiqueta del directorio no coincide con el BPB";
                    return false;
                }
                continue;
            }

            std::string name;
            std::string name_error;
            if (!assemble_lfn(pending_lfn, entry, name, name_error)) {
                why = name_error;
                return false;
            }

            const bool directory = (attributes & 0x10) != 0;
            if (!directory && (attributes & 0x20) == 0) {
                why = "una entrada no es archivo ni directorio";
                return false;
            }
            if ((attributes & 0xC0) != 0) {
                why = "una entrada usa atributos reservados";
                return false;
            }

            const std::uint32_t high =
                bpb.fs == FileSystemKind::Fat32
                    ? static_cast<std::uint32_t>(read_le16(entry + 20)) << 16
                    : 0;
            if (bpb.fs == FileSystemKind::Fat16 && read_le16(entry + 20) != 0) {
                why = "una entrada FAT16 usa el campo alto del clúster";
                return false;
            }
            const std::uint32_t cluster =
                high | static_cast<std::uint32_t>(read_le16(entry + 26));
            const std::uint32_t size = read_le32(entry + 28);

            if (name == "." || name == "..") {
                if (!directory) {
                    why = "las entradas '.' y '..' deben ser directorios";
                    return false;
                }
                continue;
            }
            if (name.empty()) {
                why = "una entrada tiene nombre vacío";
                return false;
            }

            if (directory) {
                if (size != 0 || cluster < 2) {
                    why = "un directorio tiene tamaño o clúster inválido";
                    return false;
                }
            } else {
                if (size != 0 && cluster < 2) {
                    why = "un archivo no vacío no tiene clúster inicial";
                    return false;
                }
                if (size == 0 && cluster != 0) {
                    why = "un archivo vacío tiene clúster inicial";
                    return false;
                }
            }

            Entry parsed;
            parsed.path = path.empty() ? name : path + "/" + name;
            parsed.name = name;
            parsed.directory = directory;
            parsed.cluster = cluster;
            parsed.size = size;

            const std::string lower = [](std::string text) {
                for (char& character : text) {
                    if (character >= 'A' && character <= 'Z') {
                        character =
                            static_cast<char>(character - 'A' + 'a');
                    }
                }
                return text;
            }(parsed.path);
            if (!seen_paths.insert(lower).second) {
                why = "el árbol tiene dos rutas iguales: '" + parsed.path + "'";
                return false;
            }
            entries.push_back(parsed);
        }

        if (is_root && labels != 1) {
            why = "el directorio raíz debe tener una sola etiqueta de volumen";
            return false;
        }
        (void)ended;
        (void)parent_cluster;

        for (const Entry& entry : entries) {
            if (entry.directory) {
                if (!verify_directory(entry.cluster, entry.path, false, 0,
                                      why)) {
                    return false;
                }
                continue;
            }

            std::vector<std::uint32_t> chain;
            if (entry.size > 0) {
                if (!walk_chain(entry.cluster, chain, why)) {
                    return false;
                }
                if (!mark_chain(chain, why)) {
                    return false;
                }
                const std::uint64_t wanted =
                    (entry.size + cluster_bytes - 1) / cluster_bytes;
                if (chain.size() != wanted) {
                    why = "la cadena de '" + entry.path +
                          "' no cubre el tamaño declarado";
                    return false;
                }
            }

            Sha256 hash;
            std::uint64_t remaining = entry.size;
            std::vector<std::uint8_t> run_data;
            std::size_t position = 0;
            // La FAT recién construida asigna clústeres contiguos: se leen
            // tramos de hasta 4 MiB en lugar de un pread de 512 B por clúster
            // (con 57 GB y clústeres de 512 B eran millones de syscalls).
            constexpr std::size_t kVerifyChunkBytes = 4ull * 1024ull * 1024ull;
            const std::size_t max_clusters = static_cast<std::size_t>(
                std::max<std::uint64_t>(1, kVerifyChunkBytes / cluster_bytes));
            while (position < chain.size()) {
                std::size_t end = position + 1;
                while (end < chain.size() &&
                       chain[end] == chain[end - 1] + 1 &&
                       end - position < max_clusters) {
                    ++end;
                }
                const std::uint64_t run_bytes =
                    static_cast<std::uint64_t>(end - position) * cluster_bytes;
                run_data.resize(static_cast<std::size_t>(run_bytes));
                if (!read_bytes(file, cluster_offset(chain[position]),
                                run_data.data(), run_data.size(), why, "FAT")) {
                    return false;
                }
                const std::size_t take = static_cast<std::size_t>(
                    std::min<std::uint64_t>(remaining, run_bytes));
                hash.update(run_data.data(), take);
                if (take < run_data.size() &&
                    !all_zero(run_data.data() + take,
                              run_data.size() - take)) {
                    why = "el relleno del último clúster de '" + entry.path +
                          "' no está en cero";
                    return false;
                }
                remaining -= take;
                position = end;
            }
            if (remaining != 0) {
                why = "no se pudo leer completo '" + entry.path + "'";
                return false;
            }

            actual_files.push_back(
                FileRecord{entry.path, entry.size, hash.finish_hex()});
        }
        return true;
    };

    std::string tree_error;
    const bool root_ok =
        bpb.fs == FileSystemKind::Fat16
            ? verify_directory(0, "", true, 0, tree_error)
            : verify_directory(bpb.root_cluster, "", true, 0, tree_error);
    if (!root_ok) {
        error = "FAT: " + tree_error;
        return false;
    }

    for (std::uint32_t cluster = 2; cluster <= last_cluster; ++cluster) {
        if (used[cluster] == 0 && fat_value(cluster) != 0) {
            return fail(error, "FAT", "hay un clúster libre marcado como usado.");
        }
        if (used[cluster] != 0 && fat_value(cluster) == 0) {
            return fail(error, "FAT", "hay un clúster usado marcado como libre.");
        }
    }
    for (std::size_t index = static_cast<std::size_t>(last_cluster) + 1;
         index < fat_entries; ++index) {
        const std::uint32_t raw =
            bpb.fs == FileSystemKind::Fat16
                ? read_le16(fat1.data() + index * 2)
                : read_le32(fat1.data() + index * 4);
        if (raw != 0) {
            return fail(error, "FAT", "hay entradas fuera del rango de clústeres.");
        }
    }

    std::string files_error;
    if (!same_files(actual_files, expected_files, files_error)) {
        return fail(error, "Archivos", files_error);
    }

    out.disk_bytes = file_bytes;
    std::vector<ImageRegion> regions;
    regions.push_back(ImageRegion{0, sector_size, {}});
    if (scheme == PartitionScheme::Gpt) {
        const std::uint64_t primary_bytes =
            (1 + entry_sectors) * sector_size;
        regions.push_back(
            ImageRegion{sector_size, primary_bytes, {}});
        regions.push_back(ImageRegion{backup_entries_lba * sector_size,
                                      primary_bytes, {}});
    }

    // Metadatos del volumen: BPB/FSInfo, las dos FAT y, en FAT16, la raíz fija.
    regions.push_back(ImageRegion{
        partition_offset,
        static_cast<std::uint64_t>(bpb.reserved_sectors) * sector_size, {}});
    const std::uint64_t fat1_offset =
        partition_offset +
        static_cast<std::uint64_t>(bpb.reserved_sectors) * sector_size;
    const std::uint64_t fat2_offset =
        fat1_offset + fat_bytes;
    regions.push_back(ImageRegion{fat1_offset, fat_bytes, {}});
    regions.push_back(ImageRegion{fat2_offset, fat_bytes, {}});
    if (bpb.fs == FileSystemKind::Fat16) {
        const std::uint64_t root_offset =
            fat2_offset + fat_bytes;
        regions.push_back(ImageRegion{
            root_offset,
            static_cast<std::uint64_t>(bpb.root_dir_sectors) * sector_size,
            {}});
    }
    regions.insert(regions.end(), data_regions.begin(), data_regions.end());

    std::sort(regions.begin(), regions.end(),
              [](const ImageRegion& left, const ImageRegion& right) {
                  return left.offset < right.offset;
              });
    std::vector<ImageRegion> merged;
    for (const ImageRegion& region : regions) {
        if (region.length == 0) {
            continue;
        }
        if (!merged.empty() &&
            region.offset <= merged.back().offset + merged.back().length) {
            const std::uint64_t end =
                std::max(merged.back().offset + merged.back().length,
                         region.offset + region.length);
            merged.back().length = end - merged.back().offset;
            continue;
        }
        merged.push_back(region);
    }

    for (ImageRegion& item : merged) {
        item.sha256 = hash_region(file, item.offset, item.length, error);
        if (item.sha256.empty()) {
            return false;
        }
        out.regions.push_back(item);
    }
    out.manifest_sha256 = canonical_manifest_hash(out);
    return true;
}

bool MediaVerifier::verify_against(
    const std::filesystem::path& image,
    const std::vector<MediaFile>& expected_files,
    const std::string& expected_label, const ImageManifest& expected,
    ImageManifest& out, std::string& error) const {
    if (!verify(image, expected_files, expected_label, out, error)) {
        return false;
    }
    if (out.disk_bytes != expected.disk_bytes ||
        out.regions.size() != expected.regions.size()) {
        return fail(error, "Manifiesto",
                    "el tamaño o las regiones no coinciden.");
    }
    for (std::size_t index = 0; index < out.regions.size(); ++index) {
        const ImageRegion& actual = out.regions[index];
        const ImageRegion& wanted = expected.regions[index];
        if (actual.offset != wanted.offset || actual.length != wanted.length ||
            actual.sha256 != wanted.sha256) {
            return fail(error, "Manifiesto",
                        "la región " + std::to_string(index) +
                            " no coincide con la construida.");
        }
    }
    if (out.manifest_sha256 != expected.manifest_sha256) {
        return fail(error, "Manifiesto", "el hash canónico no coincide.");
    }
    return true;
}

} // namespace booteable
