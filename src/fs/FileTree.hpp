#ifndef BOOTEABLE_FS_FILETREE_HPP
#define BOOTEABLE_FS_FILETREE_HPP

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "domain/Types.hpp"

namespace booteable {

/*
    Plan de nombre FAT de un nodo. El nombre corto ya está en formato 8.3 y
    `nt_reserved` guarda los bits de mayúsculas/minúsculas. `long_name` queda
    vacío cuando la entrada corta representa el nombre original.
*/
struct FatNamePlan {
    std::array<std::uint8_t, 11> short_name{};
    std::uint8_t nt_reserved = 0;
    std::u16string long_name;
    bool uses_long_name = false;
    std::size_t entries = 0;   // entradas LFN + entrada corta
};

struct FileTreeNode {
    std::string name;          // componente original, UTF-8
    std::string path;          // ruta relativa con '/'
    bool directory = false;
    std::uint64_t size_bytes = 0;
    std::uint64_t source_offset = 0;
    std::string sha256;
    FatNamePlan name_plan;
    std::uint32_t first_cluster = 0;   // lo completa el planificador FAT
    std::vector<FileTreeNode> children;
};

struct FileTree {
    FileTreeNode root;
    std::size_t files = 0;
    std::size_t directories = 0;
    std::size_t entries = 0;   // nombres FAT, sin la etiqueta del volumen
};

struct FileTreeResult {
    bool ok = false;
    FileTree tree;
    std::vector<ValidationIssue> issues;
    std::string error;
};

/*
    Construye un árbol normalizado y determinista a partir de las rutas de la
    ISO. Rechaza rutas absolutas, `..`, componentes vacíos, duplicados,
    conflictos archivo/directorio y nombres que no se pueden representar en FAT.
    Los directorios que solo difieren en mayúsculas se fusionan porque FAT no
    distingue caso; dos archivos con el mismo nombre plegado siguen siendo un
    conflicto. El orden de los hijos queda fijado por nombre, sin depender del
    orden de la entrada.
*/
FileTreeResult build_file_tree(const std::vector<MediaFile>& files);

// Búsqueda por ruta relativa (sin '/' inicial). Devuelve nullptr si no existe.
const FileTreeNode* find_file_node(const FileTree& tree, const std::string& path);
FileTreeNode* find_file_node(FileTree& tree, const std::string& path);

} // namespace booteable

#endif // BOOTEABLE_FS_FILETREE_HPP
