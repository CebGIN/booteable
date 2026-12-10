#ifndef BOOTEABLE_TESTS_FATTESTSUPPORT_HPP
#define BOOTEABLE_TESTS_FATTESTSUPPORT_HPP

#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <map>
#include <string>
#include <system_error>
#include <vector>

#include "core/Bytes.hpp"
#include "core/Sha256.hpp"
#include "domain/Types.hpp"
#include "fs/FatBuilder.hpp"
#include "fs/FileTree.hpp"

namespace booteable::test {

class TempVolume {
public:
    explicit TempVolume(const std::string& name)
        : path_((std::filesystem::temp_directory_path() / name).string()) {}

    ~TempVolume() {
        if (fd_ >= 0) {
            ::close(fd_);
        }
        std::error_code ignored;
        std::filesystem::remove(path_, ignored);
    }

    TempVolume(const TempVolume&) = delete;
    TempVolume& operator=(const TempVolume&) = delete;

    bool create(std::uint64_t size, std::string& error) {
        if (fd_ >= 0) {
            ::close(fd_);
            fd_ = -1;
        }
        std::error_code ignored;
        std::filesystem::remove(path_, ignored);
        fd_ = ::open(path_.c_str(), O_RDWR | O_CREAT | O_TRUNC, 0600);
        if (fd_ < 0) {
            error = "No se pudo crear el volumen temporal: " +
                    std::string(std::strerror(errno));
            return false;
        }
        if (::ftruncate(fd_, static_cast<off_t>(size)) != 0) {
            error = "No se pudo dimensionar el volumen temporal: " +
                    std::string(std::strerror(errno));
            return false;
        }
        size_ = size;
        return true;
    }

    bool write(std::uint64_t offset, const void* data, std::size_t length,
               std::string& error) {
        const auto* bytes = static_cast<const std::uint8_t*>(data);
        while (length > 0) {
            const ssize_t written =
                ::pwrite(fd_, bytes, length, static_cast<off_t>(offset));
            if (written < 0) {
                if (errno == EINTR) {
                    continue;
                }
                error = "No se pudo escribir el volumen temporal: " +
                        std::string(std::strerror(errno));
                return false;
            }
            bytes += written;
            offset += static_cast<std::uint64_t>(written);
            length -= static_cast<std::size_t>(written);
        }
        return true;
    }

    bool read(std::uint64_t offset, void* data, std::size_t length,
              std::string& error) const {
        auto* bytes = static_cast<std::uint8_t*>(data);
        while (length > 0) {
            const ssize_t got =
                ::pread(fd_, bytes, length, static_cast<off_t>(offset));
            if (got < 0) {
                if (errno == EINTR) {
                    continue;
                }
                error = "No se pudo leer el volumen temporal: " +
                        std::string(std::strerror(errno));
                return false;
            }
            if (got == 0) {
                error = "Lectura corta en el volumen temporal.";
                return false;
            }
            bytes += got;
            offset += static_cast<std::uint64_t>(got);
            length -= static_cast<std::size_t>(got);
        }
        return true;
    }

    bool prefill(std::uint8_t value, std::string& error) {
        constexpr std::size_t kChunk = 1024 * 1024;
        std::vector<std::uint8_t> buffer(std::min<std::uint64_t>(kChunk, size_),
                                         value);
        std::uint64_t offset = 0;
        while (offset < size_) {
            const std::size_t take = static_cast<std::size_t>(
                std::min<std::uint64_t>(buffer.size(), size_ - offset));
            if (!write(offset, buffer.data(), take, error)) {
                return false;
            }
            offset += take;
        }
        return true;
    }

    bool hash(std::string& digest, std::string& error) const {
        booteable::Sha256 hash;
        constexpr std::size_t kChunk = 1024 * 1024;
        std::vector<std::uint8_t> buffer(
            static_cast<std::size_t>(std::min<std::uint64_t>(kChunk, size_)));
        std::uint64_t offset = 0;
        while (offset < size_) {
            const std::size_t take = static_cast<std::size_t>(
                std::min<std::uint64_t>(buffer.size(), size_ - offset));
            if (!read(offset, buffer.data(), take, error)) {
                return false;
            }
            hash.update(buffer.data(), take);
            offset += take;
        }
        digest = hash.finish_hex();
        return true;
    }

    const std::string& path() const { return path_; }
    std::uint64_t size() const { return size_; }

private:
    std::string path_;
    int fd_ = -1;
    std::uint64_t size_ = 0;
};

inline std::vector<std::uint8_t> make_content(std::size_t size,
                                              std::uint8_t seed = 0x5A) {
    std::vector<std::uint8_t> content(size);
    for (std::size_t index = 0; index < size; ++index) {
        content[index] = static_cast<std::uint8_t>(seed + index * 31u);
    }
    return content;
}

inline booteable::MediaFile make_media_file(
    const std::string& path, const std::vector<std::uint8_t>& content) {
    booteable::MediaFile file;
    file.path = path;
    file.size_bytes = content.size();
    file.sha256 = booteable::sha256_hex(content.data(), content.size());
    return file;
}

using FileMap = std::map<std::string, std::vector<std::uint8_t>>;

inline booteable::FatSourceReader make_source(const FileMap& files) {
    return [&files](const booteable::FileTreeNode& file, std::uint64_t offset,
                    void* data, std::size_t length, std::string& error) {
        const auto found = files.find(file.path);
        if (found == files.end()) {
            error = "Archivo de prueba no encontrado: " + file.path;
            return false;
        }
        const std::vector<std::uint8_t>& content = found->second;
        if (offset > content.size() || length > content.size() - offset) {
            error = "Lectura fuera de rango en " + file.path;
            return false;
        }
        std::memcpy(data, content.data() + offset, length);
        return true;
    };
}

struct ParsedEntry {
    std::string short_name;
    std::uint8_t nt_reserved = 0;
    std::u16string long_name;
    bool has_long_name = false;
    std::uint8_t attributes = 0;
    std::uint32_t first_cluster = 0;
    std::uint32_t size = 0;
};

inline std::uint8_t test_lfn_checksum(const std::string& short_name) {
    std::uint8_t sum = 0;
    for (std::size_t index = 0; index < 11; ++index) {
        const std::uint8_t value = index < short_name.size()
                                       ? static_cast<std::uint8_t>(short_name[index])
                                       : static_cast<std::uint8_t>(' ');
        sum = static_cast<std::uint8_t>((sum & 1u) != 0
                                            ? ((sum >> 1) | 0x80u)
                                            : (sum >> 1));
        sum = static_cast<std::uint8_t>(sum + value);
    }
    return sum;
}

inline std::string trim_short_name(const std::string& name) {
    std::size_t end = name.size();
    while (end > 0 && name[end - 1] == ' ') {
        --end;
    }
    return name.substr(0, end);
}

inline std::string display_short_name(const ParsedEntry& entry) {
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
    base = trim_short_name(base);
    ext = trim_short_name(ext);
    return ext.empty() ? base : base + "." + ext;
}

inline bool parse_directory(const std::vector<std::uint8_t>& data,
                            std::vector<ParsedEntry>& entries,
                            std::string& error) {
    entries.clear();
    std::map<std::uint32_t, std::u16string> lfn_parts;
    std::uint32_t lfn_last = 0;
    std::uint8_t lfn_sum = 0;
    bool in_lfn = false;

    for (std::size_t offset = 0; offset + 32 <= data.size(); offset += 32) {
        const std::uint8_t* raw = data.data() + offset;
        if (raw[0] == 0x00) {
            for (std::size_t index = offset; index < data.size(); ++index) {
                if (data[index] != 0) {
                    error = "Hay datos después del final del directorio.";
                    return false;
                }
            }
            return true;
        }
        if (raw[0] == 0xE5) {
            error = "El directorio contiene una entrada borrada.";
            return false;
        }

        const std::uint8_t attributes = raw[11];
        if ((attributes & 0x3Fu) == 0x0Fu) {
            const std::uint32_t sequence = raw[0] & 0x1Fu;
            if (sequence == 0) {
                error = "Secuencia LFN inválida.";
                return false;
            }
            if ((raw[0] & 0x40u) != 0) {
                lfn_last = sequence;
            }
            if (in_lfn && lfn_sum != raw[13]) {
                error = "Las entradas LFN tienen checksums distintos.";
                return false;
            }
            lfn_sum = raw[13];
            std::u16string part;
            part.reserve(13);
            const std::size_t offsets[13] = {1,  3,  5,  7,  9,  14, 16,
                                             18, 20, 22, 24, 28, 30};
            for (std::size_t index = 0; index < 13; ++index) {
                part.push_back(
                    static_cast<char16_t>(booteable::read_le16(raw + offsets[index])));
            }
            lfn_parts[sequence] = part;
            in_lfn = true;
            continue;
        }

        ParsedEntry entry;
        entry.short_name = std::string(reinterpret_cast<const char*>(raw), 11);
        entry.nt_reserved = raw[12];
        entry.attributes = attributes;
        entry.first_cluster =
            (static_cast<std::uint32_t>(booteable::read_le16(raw + 20)) << 16) |
            booteable::read_le16(raw + 26);
        entry.size = booteable::read_le32(raw + 28);

        if (in_lfn) {
            if (lfn_last == 0) {
                error = "Falta la última entrada LFN.";
                return false;
            }
            if (lfn_sum != test_lfn_checksum(entry.short_name)) {
                error = "El checksum LFN no coincide.";
                return false;
            }
            std::u16string name;
            for (std::uint32_t sequence = 1; sequence <= lfn_last; ++sequence) {
                const auto part = lfn_parts.find(sequence);
                if (part == lfn_parts.end()) {
                    error = "Falta una parte de la entrada LFN.";
                    return false;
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
    error = "El directorio no tiene terminador.";
    return false;
}

inline const ParsedEntry* find_entry(const std::vector<ParsedEntry>& entries,
                                     const std::string& name) {
    for (const ParsedEntry& entry : entries) {
        if (entry.has_long_name) {
            std::string converted;
            bool ascii = true;
            for (char16_t unit : entry.long_name) {
                if (unit > 0x7E) {
                    ascii = false;
                    break;
                }
                converted.push_back(static_cast<char>(unit));
            }
            if (ascii && converted == name) {
                return &entry;
            }
        } else if (display_short_name(entry) == name) {
            return &entry;
        }
    }
    return nullptr;
}

} // namespace booteable::test

#endif // BOOTEABLE_TESTS_FATTESTSUPPORT_HPP
