#include "iso/Iso9660.hpp"

#include <algorithm>
#include <cstring>
#include <set>
#include <utility>
#include <vector>

#include "core/Bytes.hpp"

namespace booteable {
namespace {

constexpr std::uint32_t kSectorBytes = 2048;
constexpr std::uint64_t kMaxDescriptors = 64;
constexpr std::size_t kMaxDirectoryBytes = 8ull * 1024ull * 1024ull;
constexpr std::size_t kMaxEntries = 200000;
constexpr int kMaxDepth = 32;

struct Record {
    std::uint64_t lba = 0;
    std::uint64_t size_bytes = 0;
    bool directory = false;
};

struct Pending {
    std::uint64_t lba = 0;
    std::uint64_t size_bytes = 0;
    std::string parent;
    int depth = 0;
};

std::uint16_t read_be16(const std::uint8_t* data) {
    return static_cast<std::uint16_t>(static_cast<std::uint16_t>(data[0]) << 8 |
                                      data[1]);
}

bool ascii_field(const std::uint8_t* data, std::size_t length,
                 std::string& out) {
    std::string text;
    for (std::size_t index = 0; index < length; ++index) {
        const std::uint8_t value = data[index];
        if (value == 0 || value == 0x20) {
            break;
        }
        if (value < 0x20 || value > 0x7E) {
            return false;
        }
        text.push_back(static_cast<char>(value));
    }
    out = text;
    return true;
}

bool joliet_field(const std::uint8_t* data, std::size_t characters,
                  std::string& out) {
    std::string text;
    for (std::size_t index = 0; index < characters; ++index) {
        const std::uint16_t value = read_be16(data + index * 2);
        if (value == 0 || value == 0x20) {
            break;
        }
        if (value < 0x20 || value > 0x7E) {
            return false;
        }
        text.push_back(static_cast<char>(value));
    }
    out = text;
    return true;
}

bool decode_name(const std::uint8_t* data, std::size_t length, bool joliet,
                 std::string& out) {
    std::string text;
    if (joliet) {
        if (length % 2 != 0) {
            return false;
        }
        for (std::size_t index = 0; index < length; index += 2) {
            const std::uint16_t value = read_be16(data + index);
            // En Joliet el nombre no se rellena con espacios: el 0x20 es un
            // carácter válido y solo el NUL termina el identificador.
            if (value == 0) {
                break;
            }
            if (value < 0x20 || value > 0x7E) {
                return false;
            }
            text.push_back(static_cast<char>(value));
        }
    } else {
        for (std::size_t index = 0; index < length; ++index) {
            const std::uint8_t value = data[index];
            if (value == 0 || value == 0x20) {
                break;
            }
            if (value < 0x20 || value > 0x7E) {
                return false;
            }
            text.push_back(static_cast<char>(value));
        }
    }
    const std::size_t version = text.rfind(';');
    if (version != std::string::npos) {
        text.resize(version);
    }
    if (text.empty()) {
        return false;
    }
    out = text;
    return true;
}

bool normalize(const std::string& parent, const std::string& name,
               std::string& out) {
    std::string result = parent;
    std::size_t start = 0;
    while (start <= name.size()) {
        const std::size_t end = name.find('/', start);
        const std::string component =
            name.substr(start, end == std::string::npos ? std::string::npos
                                                        : end - start);
        if (component.empty() || component == "." || component == "..") {
            return false;
        }
        for (char character : component) {
            const unsigned char value = static_cast<unsigned char>(character);
            if (value < 0x20 || value > 0x7E || character == '\\') {
                return false;
            }
        }
        if (!result.empty()) {
            result.push_back('/');
        }
        result += component;
        if (end == std::string::npos) {
            break;
        }
        start = end + 1;
    }
    out = result;
    return true;
}

void parse_system_use(const std::uint8_t* record, std::size_t length,
                      bool& rock_ridge, std::string& name) {
    const std::size_t identifier = record[32];
    std::size_t position = 33 + identifier + (identifier % 2 == 0 ? 1 : 0);
    while (position + 4 <= length) {
        if (record[position] == 0 && record[position + 1] == 0) {
            return;
        }
        const std::size_t field_length = record[position + 2];
        if (field_length < 4 || position + field_length > length) {
            return;
        }
        if (std::memcmp(record + position, "RR", 2) == 0) {
            rock_ridge = true;
        }
        if (std::memcmp(record + position, "NM", 2) == 0 &&
            record[position + 3] == 1 && field_length >= 5) {
            name.assign(reinterpret_cast<const char*>(record + position + 5),
                        field_length - 5);
            rock_ridge = true;
        }
        position += field_length;
    }
}

bool record_at(const std::vector<std::uint8_t>& bytes, std::size_t offset,
               Record& record) {
    const std::uint8_t* data = bytes.data() + offset;
    if (data[0] < 34 || offset + data[0] > bytes.size() ||
        data[0] % 2 != 0 || data[1] != 0) {
        return false;
    }
    record.lba = read_le32(data + 2);
    record.size_bytes = read_le32(data + 10);
    record.directory = (data[25] & 0x02u) != 0;
    return true;
}

bool is_dot_record(const std::uint8_t* data, bool joliet) {
    if (joliet) {
        return data[32] == 2 && read_be16(data + 33) <= 1;
    }
    return data[32] == 1 && (data[33] == 0 || data[33] == 1);
}

bool parse_tree(const ImageSource& source, const Record& root, bool joliet,
                std::vector<IsoEntry>& files, bool& rock_ridge,
                std::string& error) {
    std::vector<Pending> pending;
    std::set<std::uint64_t> visited;
    std::set<std::string> paths;
    pending.push_back(Pending{root.lba, root.size_bytes, {}, 0});
    std::size_t entries = 0;

    while (!pending.empty()) {
        const Pending current = pending.back();
        pending.pop_back();

        if (!visited.insert(current.lba).second) {
            error = "El árbol ISO9660 tiene un ciclo de directorios.";
            return false;
        }
        if (current.depth > kMaxDepth) {
            error = "El árbol ISO9660 supera la profundidad soportada.";
            return false;
        }
        if (current.size_bytes == 0 || current.size_bytes > kMaxDirectoryBytes) {
            error = "El tamaño de un directorio ISO9660 no es válido.";
            return false;
        }

        std::vector<std::uint8_t> bytes(static_cast<std::size_t>(
            current.size_bytes));
        if (!source.read_at(current.lba * kSectorBytes, bytes.data(),
                            bytes.size(), error)) {
            error = "Directorio ISO9660: " + error;
            return false;
        }

        std::size_t offset = 0;
        while (offset < bytes.size()) {
            const std::size_t length = bytes[offset];
            if (length == 0) {
                offset = (offset / kSectorBytes + 1) * kSectorBytes;
                continue;
            }
            if (length < 34 || length % 2 != 0 ||
                offset + length > bytes.size()) {
                error = "Registro de directorio ISO9660 malformado.";
                return false;
            }
            const std::uint8_t* data = bytes.data() + offset;
            const std::size_t identifier = data[32];
            if (33 + identifier > length) {
                error = "Identificador ISO9660 fuera del registro.";
                return false;
            }
            if (is_dot_record(data, joliet)) {
                offset += length;
                continue;
            }

            std::string name;
            if (!decode_name(data + 33, identifier, joliet, name)) {
                error = "Nombre ISO9660 no ASCII o no representable.";
                return false;
            }
            if (!joliet) {
                parse_system_use(data, length, rock_ridge, name);
            }

            std::string path;
            if (!normalize(current.parent, name, path)) {
                error = "Ruta ISO9660 inválida: '" + name + "'.";
                return false;
            }
            if (!paths.insert(path).second) {
                error = "Ruta ISO9660 duplicada: '" + path + "'.";
                return false;
            }
            if (++entries > kMaxEntries) {
                error = "La ISO supera el número de entradas soportado.";
                return false;
            }

            Record entry;
            if (!record_at(bytes, offset, entry)) {
                error = "Registro de directorio ISO9660 malformado.";
                return false;
            }
            if (entry.directory) {
                pending.push_back(
                    Pending{entry.lba, entry.size_bytes, path, current.depth + 1});
            } else {
                files.push_back(IsoEntry{path, entry.lba * kSectorBytes,
                                         entry.size_bytes});
            }
            offset += length;
        }
    }
    return true;
}

bool has_joliet_escape(const std::vector<std::uint8_t>& descriptor) {
    if (descriptor.size() < 91) {
        return false;
    }
    const std::uint8_t* escape = descriptor.data() + 88;
    if (descriptor[87] != 0 && descriptor[87] < 3) {
        return false;
    }
    return (escape[0] == 0x25 && escape[1] == 0x2F &&
            (escape[2] == 0x45 || escape[2] == 0x46));
}

Record root_record(const std::vector<std::uint8_t>& descriptor) {
    Record record;
    const std::uint8_t* data = descriptor.data() + 156;
    record.lba = read_le32(data + 2);
    record.size_bytes = read_le32(data + 10);
    record.directory = true;
    return record;
}

bool valid_descriptor(const std::vector<std::uint8_t>& descriptor,
                      std::uint8_t type) {
    return descriptor[0] == type &&
           std::memcmp(descriptor.data() + 1, "CD001", 5) == 0 &&
           descriptor[6] == 1;
}

} // namespace

bool Iso9660::parse(const ImageSource& source, std::string& error) {
    error.clear();
    info_ = IsoInfo{};

    if (source.size() < 17ull * kSectorBytes) {
        error = "La imagen es demasiado pequeña para contener una ISO9660.";
        return false;
    }

    bool primary = false;
    bool joliet = false;
    Record primary_root;
    Record joliet_root;
    std::string primary_label;
    std::string joliet_label;

    std::vector<std::uint8_t> descriptor(kSectorBytes);
    for (std::uint64_t index = 0; index < kMaxDescriptors; ++index) {
        const std::uint64_t lba = 16 + index;
        if ((lba + 1) * kSectorBytes > source.size()) {
            break;
        }
        if (!source.read_at(lba * kSectorBytes, descriptor.data(),
                            descriptor.size(), error)) {
            error = "Descriptor ISO9660: " + error;
            return false;
        }
        if (descriptor[0] == 255 &&
            std::memcmp(descriptor.data() + 1, "CD001", 5) == 0) {
            break;
        }
        if (descriptor[0] == 0) {
            if (valid_descriptor(descriptor, 0)) {
                const std::uint32_t at_71 =
                    read_le32(descriptor.data() + 71);
                const std::uint32_t at_72 =
                    read_le32(descriptor.data() + 72);
                const std::uint64_t sectors = source.size() / kSectorBytes;
                if (at_71 != 0 && at_71 < sectors) {
                    info_.boot_catalog_lba = at_71;
                } else if (at_72 != 0 && at_72 < sectors) {
                    info_.boot_catalog_lba = at_72;
                } else {
                    info_.warnings.push_back(
                        "El descriptor de arranque no declara un catálogo "
                        "válido.");
                }
            }
            continue;
        }
        if (descriptor[0] == 1 && valid_descriptor(descriptor, 1) && !primary) {
            if (read_le16(descriptor.data() + 128) != kSectorBytes) {
                error = "La ISO usa un tamaño de bloque no soportado.";
                return false;
            }
            if (!ascii_field(descriptor.data() + 40, 32, primary_label)) {
                error = "La etiqueta de la ISO no es ASCII.";
                return false;
            }
            primary_root = root_record(descriptor);
            primary = true;
            continue;
        }
        if (descriptor[0] == 2 && valid_descriptor(descriptor, 2) && !joliet &&
            has_joliet_escape(descriptor)) {
            if (!joliet_field(descriptor.data() + 40, 16, joliet_label)) {
                info_.warnings.push_back(
                    "La etiqueta Joliet no es ASCII; se usa la de ISO9660.");
                joliet_label.clear();
            }
            joliet_root = root_record(descriptor);
            joliet = true;
        }
    }

    if (!primary) {
        return true;
    }

    info_.present = true;
    info_.volume_label = primary_label;
    bool rock_ridge = false;
    std::vector<IsoEntry> primary_files;
    if (!parse_tree(source, primary_root, false, primary_files, rock_ridge,
                    error)) {
        return false;
    }
    info_.rock_ridge = rock_ridge;
    info_.files = primary_files;

    if (joliet) {
        // Rock Ridge ya aporta nombres largos y atributos POSIX sobre el árbol
        // primario. Las ISOs de distribución (Debian, Alpine, etc.) suelen
        // declarar ambos; se prefiere Rock Ridge y no se recorre Joliet, que
        // puede contener nombres no ASCII fuera del alcance de la TUI.
        info_.joliet = true;
        if (!rock_ridge) {
            bool joliet_rock_ridge = false;
            std::vector<IsoEntry> joliet_files;
            if (parse_tree(source, joliet_root, true, joliet_files,
                           joliet_rock_ridge, error)) {
                info_.rock_ridge = info_.rock_ridge || joliet_rock_ridge;
                info_.files = joliet_files;
                if (!joliet_label.empty()) {
                    info_.volume_label = joliet_label;
                }
            } else {
                info_.joliet = false;
                std::string detail =
                    error.empty() ? std::string() : ": " + error;
                info_.warnings.push_back(
                    "El árbol Joliet no se pudo recorrer" + detail +
                    "; se usa ISO9660.");
            }
        }
    }

    return true;
}

} // namespace booteable
