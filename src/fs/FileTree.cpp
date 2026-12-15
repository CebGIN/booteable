#include "fs/FileTree.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace booteable {
namespace {

constexpr std::size_t kMaxLongNameUnits = 255;
constexpr std::size_t kLongNameUnitsPerEntry = 13;

bool is_ascii_letter(unsigned char value) {
    return (value >= 'A' && value <= 'Z') || (value >= 'a' && value <= 'z');
}

bool is_ascii_upper(unsigned char value) {
    return value >= 'A' && value <= 'Z';
}

bool is_ascii_lower(unsigned char value) {
    return value >= 'a' && value <= 'z';
}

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

// Caracteres admitidos en un nombre corto FAT además de letras y dígitos.
bool is_sfn_symbol(unsigned char value) {
    switch (value) {
    case '$':
    case '%':
    case '\'':
    case '-':
    case '_':
    case '@':
    case '~':
    case '`':
    case '!':
    case '#':
    case '^':
    case '&':
    case '(':
    case ')':
    case '{':
    case '}':
        return true;
    default:
        return false;
    }
}

bool is_sfn_char(unsigned char value) {
    return (value >= 'A' && value <= 'Z') ||
           (value >= 'a' && value <= 'z') ||
           (value >= '0' && value <= '9') || is_sfn_symbol(value);
}

bool decode_utf8(const std::string& text, std::u16string& out,
                 std::string& error) {
    out.clear();
    std::size_t index = 0;
    while (index < text.size()) {
        const unsigned char lead = static_cast<unsigned char>(text[index]);
        std::uint32_t code = 0;
        std::size_t length = 0;
        if (lead < 0x80) {
            code = lead;
            length = 1;
        } else if ((lead & 0xE0u) == 0xC0u) {
            code = lead & 0x1Fu;
            length = 2;
        } else if ((lead & 0xF0u) == 0xE0u) {
            code = lead & 0x0Fu;
            length = 3;
        } else if ((lead & 0xF8u) == 0xF0u) {
            code = lead & 0x07u;
            length = 4;
        } else {
            error = "El nombre no es UTF-8 válido.";
            return false;
        }

        if (index + length > text.size()) {
            error = "El nombre no es UTF-8 válido.";
            return false;
        }
        for (std::size_t offset = 1; offset < length; ++offset) {
            const unsigned char next =
                static_cast<unsigned char>(text[index + offset]);
            if ((next & 0xC0u) != 0x80u) {
                error = "El nombre no es UTF-8 válido.";
                return false;
            }
            code = (code << 6) | (next & 0x3Fu);
        }

        const bool overlong =
            (length == 2 && code < 0x80u) ||
            (length == 3 && code < 0x800u) ||
            (length == 4 && code < 0x10000u);
        if (overlong || code > 0x10FFFFu ||
            (code >= 0xD800u && code <= 0xDFFFu)) {
            error = "El nombre no es UTF-8 válido.";
            return false;
        }

        if (code <= 0xFFFFu) {
            out.push_back(static_cast<char16_t>(code));
        } else {
            code -= 0x10000u;
            out.push_back(static_cast<char16_t>(0xD800u + (code >> 10)));
            out.push_back(static_cast<char16_t>(0xDC00u + (code & 0x3FFu)));
        }
        index += length;
    }
    return true;
}

bool validate_component(const std::string& name, std::u16string& utf16,
                        std::string& error) {
    if (name.empty()) {
        error = "La ruta contiene un componente vacío.";
        return false;
    }
    if (name == "." || name == "..") {
        error = "La ruta contiene '.' o '..'.";
        return false;
    }
    if (name.back() == ' ' || name.back() == '.') {
        error = "El nombre '" + name + "' termina en espacio o punto.";
        return false;
    }
    if (!decode_utf8(name, utf16, error)) {
        error = "El nombre '" + name + "': " + error;
        return false;
    }
    if (utf16.size() > kMaxLongNameUnits) {
        error = "El nombre '" + name + "' supera los 255 caracteres UTF-16.";
        return false;
    }
    for (char16_t unit : utf16) {
        if (unit < 0x20u || unit == 0x7Fu) {
            error = "El nombre '" + name + "' contiene un carácter de control.";
            return false;
        }
        if (unit < 0x80u &&
            is_fat_forbidden(static_cast<unsigned char>(unit))) {
            error = "El nombre '" + name +
                    "' contiene un carácter no válido en FAT.";
            return false;
        }
    }
    return true;
}

std::string ascii_fold(const std::string& text) {
    std::string folded = text;
    for (char& character : folded) {
        if (is_ascii_upper(static_cast<unsigned char>(character))) {
            character = static_cast<char>(character - 'A' + 'a');
        }
    }
    return folded;
}

std::string folded_short_name(const std::array<std::uint8_t, 11>& name) {
    std::string text;
    text.reserve(11);
    for (std::uint8_t value : name) {
        char character = static_cast<char>(value);
        if (is_ascii_upper(static_cast<unsigned char>(character))) {
            character = static_cast<char>(character - 'A' + 'a');
        }
        text.push_back(character);
    }
    return text;
}

void copy_short_name(const std::string& name,
                     std::array<std::uint8_t, 11>& out) {
    out.fill(static_cast<std::uint8_t>(' '));
    for (std::size_t index = 0; index < 11; ++index) {
        if (index < name.size()) {
            out[index] = static_cast<std::uint8_t>(name[index]);
        }
    }
}

bool any_letter(const std::string& text, bool& has_letter, bool& all_upper,
                bool& all_lower) {
    has_letter = false;
    all_upper = true;
    all_lower = true;
    for (char character : text) {
        const unsigned char value = static_cast<unsigned char>(character);
        if (!is_ascii_letter(value)) {
            continue;
        }
        has_letter = true;
        if (!is_ascii_upper(value)) {
            all_upper = false;
        }
        if (!is_ascii_lower(value)) {
            all_lower = false;
        }
    }
    return has_letter;
}

bool split_83(const std::string& name, std::string& base, std::string& ext,
              bool& starts_with_dot) {
    starts_with_dot = name.size() > 1 && name.front() == '.';
    const std::size_t dot = name.rfind('.');
    if (dot != std::string::npos && dot > 0 && dot + 1 < name.size()) {
        base = name.substr(0, dot);
        ext = name.substr(dot + 1);
        return true;
    }
    base = name;
    ext.clear();
    return false;
}

bool can_use_natural_short(const std::string& name) {
    for (char character : name) {
        if (static_cast<unsigned char>(character) >= 0x80u) {
            return false;
        }
    }
    std::string base;
    std::string ext;
    bool starts_with_dot = false;
    const bool has_dot = split_83(name, base, ext, starts_with_dot);
    if (starts_with_dot || base.empty() || base.size() > 8 || ext.size() > 3) {
        return false;
    }
    if (base.find('.') != std::string::npos) {
        return false;
    }
    if (has_dot && ext.find('.') != std::string::npos) {
        return false;
    }
    for (char character : base) {
        if (!is_sfn_char(static_cast<unsigned char>(character))) {
            return false;
        }
    }
    for (char character : ext) {
        if (!is_sfn_char(static_cast<unsigned char>(character))) {
            return false;
        }
    }
    return true;
}

std::string sanitize_sfn_part(const std::string& text, std::size_t max_len) {
    std::string result;
    result.reserve(max_len);
    for (char character : text) {
        const unsigned char value = static_cast<unsigned char>(character);
        if (value == '.') {
            continue;
        }
        char normalized = static_cast<char>(value);
        if (is_ascii_lower(value)) {
            normalized = static_cast<char>(value - 'a' + 'A');
        }
        if (!is_sfn_char(static_cast<unsigned char>(normalized))) {
            normalized = '_';
        }
        if (result.size() < max_len) {
            result.push_back(normalized);
        }
    }
    if (result.empty()) {
        result = "_";
    }
    return result;
}

struct ShortCandidate {
    std::string text;          // 11 caracteres con espacios
    std::uint8_t nt_reserved = 0;
    bool display_exact = false;
};

ShortCandidate natural_short_candidate(const std::string& name) {
    ShortCandidate candidate;
    std::string base;
    std::string ext;
    bool starts_with_dot = false;
    split_83(name, base, ext, starts_with_dot);

    if (!can_use_natural_short(name)) {
        const std::string safe_base = sanitize_sfn_part(base, 8);
        const std::string safe_ext = sanitize_sfn_part(ext, 3);
        std::string text = safe_base;
        text.resize(8, ' ');
        const std::string padded_ext = safe_ext;
        text += padded_ext;
        text.resize(11, ' ');
        candidate.text = text;
        candidate.display_exact = false;
        return candidate;
    }

    bool base_has_letter = false;
    bool base_upper = true;
    bool base_lower = true;
    any_letter(base, base_has_letter, base_upper, base_lower);
    bool ext_has_letter = false;
    bool ext_upper = true;
    bool ext_lower = true;
    any_letter(ext, ext_has_letter, ext_upper, ext_lower);

    std::string upper_base = base;
    std::string upper_ext = ext;
    for (char& character : upper_base) {
        if (is_ascii_lower(static_cast<unsigned char>(character))) {
            character = static_cast<char>(character - 'a' + 'A');
        }
    }
    for (char& character : upper_ext) {
        if (is_ascii_lower(static_cast<unsigned char>(character))) {
            character = static_cast<char>(character - 'a' + 'A');
        }
    }

    upper_base.resize(8, ' ');
    const std::string padded_ext = upper_ext;
    candidate.text = upper_base + padded_ext;
    candidate.text.resize(11, ' ');
    candidate.nt_reserved = 0;
    if (base_has_letter && base_lower && !base_upper) {
        candidate.nt_reserved |= 0x08u;
    }
    if (ext_has_letter && ext_lower && !ext_upper) {
        candidate.nt_reserved |= 0x10u;
    }
    const bool base_case_ok = !base_has_letter || base_upper || base_lower;
    const bool ext_case_ok = !ext_has_letter || ext_upper || ext_lower;
    candidate.display_exact = base_case_ok && ext_case_ok;
    return candidate;
}

bool short_candidate_collides(
    const std::string& candidate, std::size_t index,
    const std::vector<std::string>& full_names,
    const std::vector<std::string>& used_short) {
    const std::string folded = ascii_fold(candidate);
    for (const std::string& used : used_short) {
        if (used == folded) {
            return true;
        }
    }
    for (std::size_t other = 0; other < full_names.size(); ++other) {
        if (other == index) {
            continue;
        }
        if (full_names[other] == folded) {
            return true;
        }
    }
    return false;
}

bool make_name_plan(const std::string& name, std::size_t index,
                    const std::vector<std::string>& full_names,
                    const std::vector<std::string>& used_short,
                    const std::u16string& utf16, FatNamePlan& plan,
                    std::string& error) {
    ShortCandidate candidate = natural_short_candidate(name);
    bool uses_lfn = !candidate.display_exact;

    if (short_candidate_collides(candidate.text, index, full_names,
                                 used_short)) {
        std::string base = candidate.text.substr(0, 8);
        while (!base.empty() && base.back() == ' ') {
            base.pop_back();
        }
        std::string ext = candidate.text.substr(8, 3);
        while (!ext.empty() && ext.back() == ' ') {
            ext.pop_back();
        }
        bool found = false;
        for (std::uint32_t tail = 1; tail < 1000000u; ++tail) {
            const std::string digits = std::to_string(tail);
            if (digits.size() + 1 > 8) {
                break;
            }
            const std::size_t keep = 8 - 1 - digits.size();
            if (keep == 0) {
                break;
            }
            std::string generated = base.substr(0, std::min(keep, base.size()));
            generated += "~";
            generated += digits;
            generated.resize(8, ' ');
            generated += ext;
            generated.resize(11, ' ');
            if (!short_candidate_collides(generated, index, full_names,
                                          used_short)) {
                candidate.text = generated;
                candidate.nt_reserved = 0;
                uses_lfn = true;
                found = true;
                break;
            }
        }
        if (!found) {
            error = "No se pudo generar un nombre corto único para '" + name +
                    "'.";
            return false;
        }
    }

    copy_short_name(candidate.text, plan.short_name);
    plan.nt_reserved = candidate.nt_reserved;
    plan.uses_long_name = uses_lfn;
    plan.long_name = uses_lfn ? utf16 : std::u16string();
    plan.entries = 1;
    if (uses_lfn) {
        plan.entries +=
            (utf16.size() + kLongNameUnitsPerEntry - 1) / kLongNameUnitsPerEntry;
    }
    return true;
}

bool assign_names(FileTreeNode& directory, std::string& error) {
    std::vector<std::string> full_names;
    full_names.reserve(directory.children.size());
    for (const FileTreeNode& child : directory.children) {
        full_names.push_back(ascii_fold(child.name));
    }

    std::vector<std::string> used_short;
    used_short.reserve(directory.children.size());
    for (std::size_t index = 0; index < directory.children.size(); ++index) {
        FileTreeNode& child = directory.children[index];
        std::u16string utf16;
        std::string component_error;
        if (!validate_component(child.name, utf16, component_error)) {
            error = component_error;
            return false;
        }
        if (!make_name_plan(child.name, index, full_names, used_short, utf16,
                            child.name_plan, error)) {
            return false;
        }
        used_short.push_back(folded_short_name(child.name_plan.short_name));
    }

    for (FileTreeNode& child : directory.children) {
        if (child.directory && !assign_names(child, error)) {
            return false;
        }
    }
    return true;
}

void sort_tree(FileTreeNode& node) {
    std::sort(node.children.begin(), node.children.end(),
              [](const FileTreeNode& left, const FileTreeNode& right) {
                  return left.name < right.name;
              });
    for (FileTreeNode& child : node.children) {
        sort_tree(child);
    }
}

bool split_path(const std::string& path, std::vector<std::string>& parts,
                std::string& error) {
    if (path.empty()) {
        error = "La ruta está vacía.";
        return false;
    }
    if (path.front() == '/') {
        error = "La ruta no puede ser absoluta.";
        return false;
    }
    if (path.back() == '/') {
        error = "La ruta no puede terminar en '/'.";
        return false;
    }
    if (path.find('\\') != std::string::npos) {
        error = "La ruta debe usar '/' como separador.";
        return false;
    }

    std::size_t start = 0;
    while (start <= path.size()) {
        const std::size_t slash = path.find('/', start);
        const std::string part =
            slash == std::string::npos ? path.substr(start)
                                       : path.substr(start, slash - start);
        if (part.empty()) {
            error = "La ruta contiene un componente vacío.";
            return false;
        }
        parts.push_back(part);
        if (slash == std::string::npos) {
            break;
        }
        start = slash + 1;
    }
    return true;
}

bool insert_file(FileTreeNode& root, const MediaFile& file,
                 std::vector<ValidationIssue>& issues) {
    std::vector<std::string> parts;
    std::string error;
    if (!split_path(file.path, parts, error)) {
        issues.push_back(ValidationIssue{file.path, error});
        return false;
    }

    for (const std::string& part : parts) {
        std::u16string utf16;
        if (!validate_component(part, utf16, error)) {
            issues.push_back(ValidationIssue{file.path, error});
            return false;
        }
    }

    FileTreeNode* current = &root;
    for (std::size_t index = 0; index < parts.size(); ++index) {
        const std::string& part = parts[index];
        const bool last = index + 1 == parts.size();

        FileTreeNode* exact = nullptr;
        for (FileTreeNode& child : current->children) {
            if (child.name == part) {
                exact = &child;
                break;
            }
        }
        if (exact != nullptr) {
            if (last) {
                issues.push_back(ValidationIssue{
                    file.path, "La ruta está repetida en la imagen."});
                return false;
            }
            if (!exact->directory) {
                issues.push_back(ValidationIssue{
                    file.path,
                    "La ruta usa un archivo como si fuera un directorio."});
                return false;
            }
            current = exact;
            continue;
        }

        // La FAT no distingue mayúsculas. Si el nombre plegado corresponde a
        // un directorio y el componente nuevo también lo es, se fusiona: las
        // ISOs de Debian/Ubuntu traen, por ejemplo, EFI/BOOT y EFI/boot.
        const std::string folded = ascii_fold(part);
        FileTreeNode* folded_match = nullptr;
        for (FileTreeNode& child : current->children) {
            if (ascii_fold(child.name) == folded) {
                folded_match = &child;
                break;
            }
        }
        if (folded_match != nullptr) {
            if (!last && folded_match->directory) {
                current = folded_match;
                continue;
            }
            issues.push_back(ValidationIssue{
                file.path, "Hay dos nombres que colisionan en FAT: '" +
                               folded_match->name + "' y '" + part + "'."});
            return false;
        }

        FileTreeNode node;
        node.name = part;
        node.directory = !last;
        node.path = current->path.empty() ? part : current->path + "/" + part;
        if (last) {
            node.size_bytes = file.size_bytes;
            node.source_offset = file.source_offset;
            node.sha256 = file.sha256;
        }
        current->children.push_back(std::move(node));
        current = &current->children.back();
    }
    return true;
}

void collect_stats(const FileTreeNode& node, FileTree& tree) {
    if (node.directory) {
        ++tree.directories;
    } else {
        ++tree.files;
    }
    tree.entries += node.name_plan.entries;
    for (const FileTreeNode& child : node.children) {
        collect_stats(child, tree);
    }
}

} // namespace

FileTreeResult build_file_tree(const std::vector<MediaFile>& files) {
    FileTreeResult result;
    result.tree.root.directory = true;

    for (const MediaFile& file : files) {
        insert_file(result.tree.root, file, result.issues);
    }

    if (!result.issues.empty()) {
        result.ok = false;
        result.error = result.issues.front().field + ": " +
                       result.issues.front().message;
        return result;
    }

    sort_tree(result.tree.root);
    std::string error;
    if (!assign_names(result.tree.root, error)) {
        result.issues.push_back(ValidationIssue{"name", error});
        result.ok = false;
        result.error = error;
        return result;
    }

    for (const FileTreeNode& child : result.tree.root.children) {
        collect_stats(child, result.tree);
    }
    result.ok = true;
    return result;
}

const FileTreeNode* find_file_node(const FileTree& tree, const std::string& path) {
    if (path.empty()) {
        return &tree.root;
    }
    const FileTreeNode* current = &tree.root;
    std::size_t start = 0;
    while (start <= path.size()) {
        const std::size_t slash = path.find('/', start);
        const std::string part =
            slash == std::string::npos ? path.substr(start)
                                       : path.substr(start, slash - start);
        if (part.empty()) {
            return nullptr;
        }
        const FileTreeNode* next = nullptr;
        for (const FileTreeNode& child : current->children) {
            if (child.name == part) {
                next = &child;
                break;
            }
        }
        if (next == nullptr) {
            return nullptr;
        }
        current = next;
        if (slash == std::string::npos) {
            break;
        }
        start = slash + 1;
    }
    return current;
}

FileTreeNode* find_file_node(FileTree& tree, const std::string& path) {
    return const_cast<FileTreeNode*>(
        find_file_node(static_cast<const FileTree&>(tree), path));
}

} // namespace booteable
