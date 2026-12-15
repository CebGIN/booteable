#include "fs/FileTree.hpp"

#include <cstdint>
#include <string>
#include <vector>

#include "TestHarness.hpp"

namespace {

using booteable::FileTreeResult;
using booteable::FileTreeNode;
using booteable::MediaFile;

MediaFile make_file(const std::string& path, std::uint64_t size = 1,
                    std::uint64_t source_offset = 0,
                    const std::string& sha256 = {}) {
    MediaFile file;
    file.path = path;
    file.size_bytes = size;
    file.source_offset = source_offset;
    file.sha256 = sha256;
    return file;
}

bool contains(const std::string& text, const std::string& needle) {
    return text.find(needle) != std::string::npos;
}

std::string short_text(const FileTreeNode& node) {
    return std::string(reinterpret_cast<const char*>(node.name_plan.short_name.data()),
                       node.name_plan.short_name.size());
}

std::string long_text(const FileTreeNode& node) {
    std::string text;
    for (char16_t unit : node.name_plan.long_name) {
        text += static_cast<char>(unit & 0xFF);
        text += static_cast<char>((unit >> 8) & 0xFF);
    }
    return text;
}

const FileTreeNode* child(const FileTreeNode& node, const std::string& name) {
    for (const FileTreeNode& candidate : node.children) {
        if (candidate.name == name) {
            return &candidate;
        }
    }
    return nullptr;
}

bool expect_invalid(const std::vector<MediaFile>& files,
                    const std::string& needle) {
    const FileTreeResult result = booteable::build_file_tree(files);
    if (result.ok) {
        return false;
    }
    return contains(result.error, needle);
}

std::string tree_signature(const FileTreeNode& node) {
    std::string text = node.path + "|" + short_text(node) + "|" +
                       std::to_string(node.name_plan.nt_reserved) + "|" +
                       long_text(node) + "|" +
                       std::to_string(node.name_plan.entries) + "|" +
                       std::to_string(node.size_bytes) + "\n";
    for (const FileTreeNode& child : node.children) {
        text += tree_signature(child);
    }
    return text;
}

} // namespace

void run_file_tree_tests() {
    {
        const std::vector<MediaFile> files = {
            make_file("EFI/BOOT/BOOTX64.EFI", 1200, 10),
            make_file("isolinux/isolinux.cfg", 100, 2000),
            make_file("isolinux/isolinux.bin", 2048, 3000),
            make_file("boot/grub/grub.cfg", 50, 5000),
            make_file("README", 10, 6000),
            make_file("docs/very-long-file-name.txt", 20, 7000),
        };
        const FileTreeResult result = booteable::build_file_tree(files);
        CHECK(result.ok);
        CHECK_EQ(result.tree.files, std::size_t{6});
        CHECK_EQ(result.tree.directories, std::size_t{6});
        CHECK_EQ(result.tree.root.children.size(), std::size_t{5});
        CHECK_EQ(result.tree.root.children[0].name, std::string("EFI"));
        CHECK_EQ(result.tree.root.children[1].name, std::string("README"));
        CHECK_EQ(result.tree.root.children[2].name, std::string("boot"));
        CHECK_EQ(result.tree.root.children[3].name, std::string("docs"));
        CHECK_EQ(result.tree.root.children[4].name, std::string("isolinux"));

        const FileTreeNode* efi = child(result.tree.root, "EFI");
        CHECK(efi != nullptr);
        if (efi != nullptr) {
            CHECK(efi->directory);
            CHECK_EQ(efi->path, std::string("EFI"));
            const FileTreeNode* boot = child(*efi, "BOOT");
            CHECK(boot != nullptr);
            if (boot != nullptr) {
                const FileTreeNode* loader = child(*boot, "BOOTX64.EFI");
                CHECK(loader != nullptr);
                if (loader != nullptr) {
                    CHECK(!loader->name_plan.uses_long_name);
                    CHECK_EQ(short_text(*loader), std::string("BOOTX64 EFI"));
                    CHECK_EQ(loader->name_plan.nt_reserved, std::uint8_t{0});
                    CHECK_EQ(loader->name_plan.entries, std::size_t{1});
                    CHECK_EQ(loader->size_bytes, 1200ull);
                    CHECK_EQ(loader->source_offset, 10ull);
                }
            }
        }

        const FileTreeNode* isolinux = child(result.tree.root, "isolinux");
        CHECK(isolinux != nullptr);
        if (isolinux != nullptr) {
            const FileTreeNode* config = child(*isolinux, "isolinux.cfg");
            CHECK(config != nullptr);
            if (config != nullptr) {
                CHECK(!config->name_plan.uses_long_name);
                CHECK_EQ(short_text(*config), std::string("ISOLINUXCFG"));
                CHECK_EQ(config->name_plan.nt_reserved, std::uint8_t{0x18});
            }
        }

        const FileTreeNode* readme = child(result.tree.root, "README");
        CHECK(readme != nullptr);
        if (readme != nullptr) {
            CHECK(!readme->name_plan.uses_long_name);
            CHECK_EQ(short_text(*readme), std::string("README     "));
        }

        const FileTreeNode* docs = child(result.tree.root, "docs");
        CHECK(docs != nullptr);
        if (docs != nullptr) {
            const FileTreeNode* long_file =
                child(*docs, "very-long-file-name.txt");
            CHECK(long_file != nullptr);
            if (long_file != nullptr) {
                CHECK(long_file->name_plan.uses_long_name);
                CHECK_EQ(short_text(*long_file).substr(0, 8),
                         std::string("VERY-LON"));
                CHECK_EQ(long_file->name_plan.entries, std::size_t{3});
            }
        }

        const FileTreeNode* found =
            booteable::find_file_node(result.tree, "EFI/BOOT/BOOTX64.EFI");
        CHECK(found != nullptr);
        if (found != nullptr) {
            CHECK_EQ(found->size_bytes, 1200ull);
        }
        CHECK(booteable::find_file_node(result.tree, "EFI/BOOT/MISSING") ==
              nullptr);
    }

    {
        // Rutas y nombres inválidos.
        CHECK(expect_invalid({make_file("/etc/passwd")}, "absoluta"));
        CHECK(expect_invalid({make_file("a/../b")}, "'.' o '..'"));
        CHECK(expect_invalid({make_file("a/..")}, "'.' o '..'"));
        CHECK(expect_invalid({make_file("a//b")}, "componente vacío"));
        CHECK(expect_invalid({make_file("a/")}, "terminar en '/'"));
        CHECK(expect_invalid({make_file("a\\b")}, "separador"));
        CHECK(expect_invalid({make_file("")}, "vacía"));
        CHECK(expect_invalid({make_file("a"), make_file("a")}, "repetida"));
        CHECK(expect_invalid({make_file("a"), make_file("a/b")},
                             "archivo como si fuera un directorio"));
        CHECK(expect_invalid({make_file("bad?name")}, "no válido en FAT"));
        CHECK(expect_invalid({make_file("bad\nname")}, "control"));
        CHECK(expect_invalid({make_file("trail.")}, "termina en espacio o punto"));
        CHECK(expect_invalid({make_file("trail ")}, "termina en espacio o punto"));
        CHECK(expect_invalid({make_file(std::string(256, 'a') + ".txt")},
                             "255"));
    }

    {
        // La FAT no distingue mayúsculas de minúsculas. Dos archivos con el
        // mismo nombre plegado colisionan; dos directorios se fusionan porque
        // las ISOs reales traen EFI/BOOT y EFI/boot.
        CHECK(expect_invalid({make_file("README"), make_file("readme")},
                             "colisionan"));

        const FileTreeResult merged = booteable::build_file_tree(
            {make_file("Dir/a.txt"), make_file("dir/b.txt")});
        CHECK(merged.ok);
        CHECK_EQ(merged.tree.root.children.size(), std::size_t{1});
        if (merged.tree.root.children.size() == 1) {
            const FileTreeNode* dir = child(merged.tree.root, "Dir");
            CHECK(dir != nullptr);
            if (dir != nullptr) {
                CHECK(dir->directory);
                CHECK(child(*dir, "a.txt") != nullptr);
                CHECK(child(*dir, "b.txt") != nullptr);
            }
        }
    }

    {
        const FileTreeResult result = booteable::build_file_tree(
            {make_file("longfilenameone.txt"),
             make_file("longfilenametwo.txt")});
        CHECK(result.ok);
        CHECK_EQ(result.tree.root.children.size(), std::size_t{2});
        if (result.tree.root.children.size() == 2) {
            const FileTreeNode& first = result.tree.root.children[0];
            const FileTreeNode& second = result.tree.root.children[1];
            CHECK(first.name_plan.uses_long_name);
            CHECK(second.name_plan.uses_long_name);
            CHECK_EQ(short_text(first), std::string("LONGFILETXT"));
            CHECK_EQ(short_text(second), std::string("LONGFI~1TXT"));
        }
    }

    {
        // Un nombre corto literal no puede ser reutilizado por otro archivo.
        const FileTreeResult result = booteable::build_file_tree(
            {make_file("LONGFI~1.TXT"), make_file("longfilenameone.txt")});
        CHECK(result.ok);
        if (result.ok) {
            CHECK_EQ(result.tree.root.children.size(), std::size_t{2});
            if (result.tree.root.children.size() == 2) {
                const FileTreeNode* literal =
                    child(result.tree.root, "LONGFI~1.TXT");
                const FileTreeNode* long_file =
                    child(result.tree.root, "longfilenameone.txt");
                CHECK(literal != nullptr);
                CHECK(long_file != nullptr);
                if (literal != nullptr && long_file != nullptr) {
                    CHECK(short_text(*literal) != short_text(*long_file));
                }
            }
        }
    }

    {
        // UTF-8 se conserva en LFN y se decodifica a UTF-16.
        const FileTreeResult result = booteable::build_file_tree(
            {make_file("datos/ñandú.txt"), make_file("datos/😀.txt")});
        CHECK(result.ok);
        if (result.ok) {
            const FileTreeNode* datos = child(result.tree.root, "datos");
            CHECK(datos != nullptr);
            if (datos != nullptr) {
                const FileTreeNode* accented = child(*datos, "ñandú.txt");
                CHECK(accented != nullptr);
                if (accented != nullptr) {
                    CHECK(accented->name_plan.uses_long_name);
                    CHECK(!accented->name_plan.long_name.empty());
                    CHECK_EQ(static_cast<std::uint16_t>(
                                 accented->name_plan.long_name.front()),
                             std::uint16_t{0x00F1});
                }
                const FileTreeNode* emoji = child(*datos, "😀.txt");
                CHECK(emoji != nullptr);
                if (emoji != nullptr) {
                    CHECK(emoji->name_plan.uses_long_name);
                    CHECK_EQ(emoji->name_plan.long_name.size(), std::size_t{6});
                    CHECK_EQ(static_cast<std::uint16_t>(
                                 emoji->name_plan.long_name[0]),
                             std::uint16_t{0xD83D});
                }
            }
        }
    }

    {
        // El árbol no depende del orden de entrada.
        const std::vector<MediaFile> files = {
            make_file("z/last.txt", 3, 300),
            make_file("a/first.txt", 1, 100),
            make_file("m/middle.txt", 2, 200),
            make_file("ROOT", 4, 400),
        };
        std::vector<MediaFile> reversed(files.rbegin(), files.rend());
        const FileTreeResult first = booteable::build_file_tree(files);
        const FileTreeResult second = booteable::build_file_tree(reversed);
        CHECK(first.ok);
        CHECK(second.ok);
        if (first.ok && second.ok) {
            CHECK_EQ(tree_signature(first.tree.root),
                     tree_signature(second.tree.root));
        }
    }

    {
        const FileTreeResult empty = booteable::build_file_tree({});
        CHECK(empty.ok);
        CHECK_EQ(empty.tree.files, std::size_t{0});
        CHECK_EQ(empty.tree.directories, std::size_t{0});
        CHECK_EQ(empty.tree.entries, std::size_t{0});
        CHECK_EQ(empty.tree.root.children.size(), std::size_t{0});
    }
}
