#include "fs/FatLayout.hpp"
#include "fs/FatBuilder.hpp"
#include "fs/FsVerifier.hpp"

#include <algorithm>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "FatTestSupport.hpp"
#include "TestHarness.hpp"
#include "core/Bytes.hpp"
#include "fs/FileTree.hpp"

namespace {

constexpr std::uint64_t kMib = 1024ull * 1024ull;
constexpr std::uint64_t kGib = 1024ull * kMib;

booteable::FatVolumeSpec make_spec(std::uint64_t volume_bytes,
                                   std::uint32_t sector_size = 512,
                                   std::uint32_t cluster_bytes = 0) {
    booteable::FatVolumeSpec spec;
    spec.volume_bytes = volume_bytes;
    spec.sector_size = sector_size;
    spec.fs = booteable::FileSystemKind::Fat32;
    spec.cluster_bytes = cluster_bytes;
    spec.volume_label = "BOOTLAB";
    return spec;
}

booteable::FileTree make_tree(const std::vector<booteable::MediaFile>& files) {
    return booteable::build_file_tree(files).tree;
}

booteable::MediaFile make_file(const std::string& path,
                               std::uint64_t size_bytes = 0) {
    booteable::MediaFile file;
    file.path = path;
    file.size_bytes = size_bytes;
    return file;
}

bool contains(const std::string& text, const std::string& needle) {
    return text.find(needle) != std::string::npos;
}

struct Fixture {
    booteable::FileTree tree;
    booteable::test::FileMap files;
};

Fixture make_fixture(
    const std::vector<std::pair<std::string, std::size_t>>& specs) {
    Fixture fixture;
    std::vector<booteable::MediaFile> media;
    std::uint8_t seed = 0x71;
    for (const auto& spec : specs) {
        const std::vector<std::uint8_t> content =
            booteable::test::make_content(spec.second, seed++);
        fixture.files[spec.first] = content;
        media.push_back(booteable::test::make_media_file(spec.first, content));
    }
    fixture.tree = booteable::build_file_tree(media).tree;
    return fixture;
}

booteable::FatSink make_sink(booteable::test::TempVolume& volume) {
    return [&volume](std::uint64_t offset, const void* data,
                     std::size_t length, std::string& error) {
        return volume.write(offset, data, length, error);
    };
}

booteable::FatReader make_reader(
    const booteable::test::TempVolume& volume) {
    return [&volume](std::uint64_t offset, void* data, std::size_t length,
                     std::string& error) {
        return volume.read(offset, data, length, error);
    };
}

bool all_value(const std::vector<std::uint8_t>& data, std::uint8_t value) {
    for (std::uint8_t byte : data) {
        if (byte != value) {
            return false;
        }
    }
    return true;
}

std::uint32_t fat32_entry(const std::vector<std::uint8_t>& fat,
                          std::uint32_t cluster) {
    return booteable::read_le32(fat.data() + cluster * 4) & 0x0FFFFFFFu;
}

} // namespace

void run_fat32_generic_tests() {
    using booteable::FatVolumeInfo;
    using booteable::FatVolumePlan;

    {
        const booteable::FatVolumeSpec spec = make_spec(40ull * kMib);
        FatVolumeInfo info;
        std::string error;
        CHECK(booteable::compute_fat_geometry(spec, info, error));
        CHECK(info.fs == booteable::FileSystemKind::Fat32);
        CHECK_EQ(info.sector_size, 512u);
        CHECK_EQ(info.cluster_bytes, 512u);
        CHECK_EQ(info.cluster_sectors, 1u);
        CHECK_EQ(info.reserved_sectors, 32u);
        CHECK_EQ(info.fat_count, 2u);
        CHECK_EQ(info.root_entries, 0u);
        CHECK_EQ(info.root_cluster, 2u);
        CHECK_EQ(info.total_sectors, 81920ull);
        CHECK_EQ(info.root_dir_sectors, 0ull);
        CHECK(info.cluster_count >= 65525u);
        CHECK_EQ(info.first_data_sector, 32ull + 2ull * info.fat_sectors);
        CHECK_EQ(info.root_offset, info.data_offset);
        CHECK_EQ(info.fat_offset, 32ull * 512ull);
        CHECK(info.uses_fsinfo);
    }

    {
        FatVolumeInfo info;
        std::string error;
        CHECK(!booteable::compute_fat_geometry(make_spec(16ull * kMib), info,
                                                error));
        CHECK(contains(error, "FAT32"));
    }

    {
        const booteable::FatVolumeSpec spec = make_spec(5ull * kGib);
        FatVolumeInfo info;
        std::string error;
        CHECK(booteable::compute_fat_geometry(spec, info, error));
        CHECK_EQ(info.cluster_bytes, 512u);
        CHECK(info.cluster_count >= 65525u);
    }

    {
        const booteable::FatVolumeSpec spec = make_spec(40ull * kMib);
        FatVolumePlan plan;
        std::string error;
        CHECK(booteable::plan_fat_volume(spec, make_tree({}), plan, error));
        CHECK_EQ(plan.tree.root.first_cluster, 2u);
        CHECK_EQ(plan.info.root_cluster, 2u);
        CHECK_EQ(plan.info.used_clusters, 1u);
        CHECK_EQ(plan.free_clusters, plan.info.cluster_count - 1u);
        CHECK_EQ(plan.next_free_cluster, 3u);
    }

    {
        // Un directorio raíz que no entra en un clúster usa una cadena.
        std::vector<booteable::MediaFile> files;
        for (int index = 0; index < 3000; ++index) {
            files.push_back(make_file("file" + std::to_string(index)));
        }
        const booteable::FatVolumeSpec spec = make_spec(40ull * kMib);
        FatVolumePlan plan;
        std::string error;
        CHECK(booteable::plan_fat_volume(spec, make_tree(files), plan, error));
        CHECK(plan.info.used_clusters > 1u);
        CHECK_EQ(plan.tree.root.first_cluster, 2u);
        CHECK_EQ(plan.next_free_cluster, 2u + plan.info.used_clusters);
        CHECK_EQ(plan.free_clusters,
                 plan.info.cluster_count - plan.info.used_clusters);
    }

    {
        const booteable::FileTree tree =
            make_tree({make_file("four-gib.bin", 0xFFFFFFFFull)});
        const booteable::FatVolumeSpec spec = make_spec(5ull * kGib);
        FatVolumePlan plan;
        std::string error;
        CHECK(booteable::plan_fat_volume(spec, tree, plan, error));
        CHECK_EQ(plan.data_bytes, 0xFFFFFFFFull);
        CHECK_EQ(plan.info.used_clusters,
                 static_cast<std::uint32_t>(
                     (0xFFFFFFFFull + 511ull) / 512ull + 1ull));
        CHECK_EQ(plan.free_clusters,
                 plan.info.cluster_count - plan.info.used_clusters);
    }

    {
        const booteable::FileTree tree =
            make_tree({make_file("too-big.bin", 0x100000000ull)});
        FatVolumePlan plan;
        std::string error;
        CHECK(!booteable::plan_fat_volume(make_spec(5ull * kGib), tree, plan,
                                           error));
        CHECK(contains(error, "4 GiB − 1"));
    }

    {
        FatVolumeInfo info;
        std::string error;
        CHECK(!booteable::compute_fat_geometry(make_spec(40ull * kMib, 512, 1000),
                                                info, error));
        CHECK(contains(error, "potencia"));
        CHECK(!booteable::compute_fat_geometry(make_spec(40ull * kMib, 512, 131072),
                                                info, error));
        CHECK(contains(error, "potencia"));
        CHECK(booteable::compute_fat_geometry(make_spec(300ull * kMib, 512, 4096),
                                               info, error));
        CHECK_EQ(info.cluster_bytes, 4096u);
    }

    {
        const booteable::FatVolumeSpec spec = make_spec(260ull * kMib, 4096);
        FatVolumeInfo info;
        std::string error;
        CHECK(booteable::compute_fat_geometry(spec, info, error));
        CHECK_EQ(info.sector_size, 4096u);
        CHECK_EQ(info.cluster_bytes, 4096u);
        CHECK_EQ(info.root_entries, 0u);
        CHECK_EQ(info.root_cluster, 2u);
        CHECK_EQ(info.total_sectors, 66560ull);
        CHECK(info.cluster_count >= 65525u);
    }

    {
        const booteable::FatVolumeSpec spec = make_spec(40ull * kMib);
        const booteable::FileTree tree =
            make_tree({make_file("one.bin", 1000),
                       make_file("dir/two.bin", 2000)});
        FatVolumePlan first;
        FatVolumePlan second;
        std::string error;
        CHECK(booteable::plan_fat_volume(spec, tree, first, error));
        CHECK(booteable::plan_fat_volume(spec, tree, second, error));
        CHECK_EQ(first.info.fat_sectors, second.info.fat_sectors);
        CHECK_EQ(first.info.used_clusters, second.info.used_clusters);
        CHECK_EQ(first.next_free_cluster, second.next_free_cluster);
        const booteable::FileTreeNode* first_dir =
            booteable::find_file_node(first.tree, "dir");
        const booteable::FileTreeNode* second_dir =
            booteable::find_file_node(second.tree, "dir");
        CHECK(first_dir != nullptr);
        CHECK(second_dir != nullptr);
        if (first_dir != nullptr && second_dir != nullptr) {
            CHECK_EQ(first_dir->first_cluster, second_dir->first_cluster);
        }
    }

    {
        // Construcción real de FAT32: FSInfo, respaldo del boot sector, raíz
        // encadenada, LFN y archivos multi-clúster.
        const booteable::FatVolumeSpec spec = make_spec(40ull * kMib);
        const Fixture fixture = make_fixture({{"README", 10},
                                               {"dir/data.bin", 2000},
                                               {"dir/long-file-name.txt", 700},
                                               {"empty.txt", 0}});
        booteable::test::TempVolume volume("booteable-wp10-fat32.img");
        std::string error;
        CHECK(volume.create(spec.volume_bytes, error));
        booteable::FatBuildResult result;
        CHECK(booteable::build_fat_volume(
            spec, fixture.tree, booteable::test::make_source(fixture.files),
            make_sink(volume), {}, result));
        CHECK(result.ok);
        CHECK(!result.cancelled);
        CHECK_EQ(result.plan.info.cluster_bytes, 512u);

        std::vector<std::uint8_t> boot(512);
        CHECK(volume.read(0, boot.data(), boot.size(), error));
        CHECK_EQ(booteable::read_le16(boot.data() + 11), 512u);
        CHECK_EQ(boot[13], 1u);
        CHECK_EQ(booteable::read_le16(boot.data() + 14), 32u);
        CHECK_EQ(boot[16], 2u);
        CHECK_EQ(booteable::read_le16(boot.data() + 17), 0u);
        CHECK_EQ(booteable::read_le16(boot.data() + 19), 0u);
        CHECK_EQ(booteable::read_le32(boot.data() + 32), 81920u);
        CHECK_EQ(booteable::read_le16(boot.data() + 22), 0u);
        CHECK_EQ(booteable::read_le32(boot.data() + 36),
                 result.plan.info.fat_sectors);
        CHECK_EQ(booteable::read_le16(boot.data() + 40), 0u);
        CHECK_EQ(booteable::read_le16(boot.data() + 42), 0u);
        CHECK_EQ(booteable::read_le32(boot.data() + 44), 2u);
        CHECK_EQ(booteable::read_le16(boot.data() + 48), 1u);
        CHECK_EQ(booteable::read_le16(boot.data() + 50), 6u);
        CHECK_EQ(boot[64], 0x80u);
        CHECK_EQ(boot[66], 0x29u);
        CHECK_EQ(booteable::read_le32(boot.data() + 67), 0x424F4F54u);
        CHECK(std::string(reinterpret_cast<const char*>(boot.data() + 71),
                          11) == "BOOTLAB    ");
        CHECK(std::string(reinterpret_cast<const char*>(boot.data() + 82),
                          8) == "FAT32   ");
        CHECK_EQ(boot[510], 0x55u);

        std::vector<std::uint8_t> fsinfo(512);
        std::vector<std::uint8_t> fsinfo_copy(512);
        CHECK(volume.read(512, fsinfo.data(), fsinfo.size(), error));
        CHECK(volume.read(7ull * 512, fsinfo_copy.data(), fsinfo_copy.size(),
                          error));
        CHECK(fsinfo == fsinfo_copy);
        CHECK_EQ(booteable::read_le32(fsinfo.data()), 0x41615252u);
        CHECK_EQ(booteable::read_le32(fsinfo.data() + 484), 0x61417272u);
        CHECK_EQ(booteable::read_le32(fsinfo.data() + 488),
                 result.plan.free_clusters);
        CHECK_EQ(booteable::read_le32(fsinfo.data() + 492),
                 result.plan.next_free_cluster);
        CHECK_EQ(booteable::read_le32(fsinfo.data() + 508), 0xAA550000u);

        std::vector<std::uint8_t> backup(512);
        CHECK(volume.read(6ull * 512, backup.data(), backup.size(), error));
        CHECK(backup == boot);

        const std::uint64_t fat_bytes =
            static_cast<std::uint64_t>(result.plan.info.fat_sectors) * 512ull;
        std::vector<std::uint8_t> fat1(static_cast<std::size_t>(fat_bytes));
        std::vector<std::uint8_t> fat2(static_cast<std::size_t>(fat_bytes));
        CHECK(volume.read(result.plan.info.fat_offset, fat1.data(), fat1.size(),
                          error));
        CHECK(volume.read(result.plan.info.fat2_offset, fat2.data(), fat2.size(),
                          error));
        CHECK(fat1 == fat2);
        CHECK_EQ(fat32_entry(fat1, 0), 0x0FFFFFF8u);
        CHECK_EQ(fat32_entry(fat1, 1), 0x0FFFFFFFu);

        const booteable::FileTreeNode* readme =
            booteable::find_file_node(result.plan.tree, "README");
        const booteable::FileTreeNode* data =
            booteable::find_file_node(result.plan.tree, "dir/data.bin");
        const booteable::FileTreeNode* long_file =
            booteable::find_file_node(result.plan.tree,
                                      "dir/long-file-name.txt");
        const booteable::FileTreeNode* dir =
            booteable::find_file_node(result.plan.tree, "dir");
        CHECK(readme != nullptr);
        CHECK(data != nullptr);
        CHECK(long_file != nullptr);
        CHECK(dir != nullptr);
        if (readme != nullptr && data != nullptr && long_file != nullptr &&
            dir != nullptr) {
            CHECK_EQ(fat32_entry(fat1, 2), 0x0FFFFFFFu);
            CHECK_EQ(fat32_entry(fat1, readme->first_cluster), 0x0FFFFFFFu);
            CHECK_EQ(fat32_entry(fat1, data->first_cluster),
                     data->first_cluster + 1u);
            CHECK_EQ(fat32_entry(fat1, data->first_cluster + 3), 0x0FFFFFFFu);
            CHECK_EQ(fat32_entry(fat1, dir->first_cluster), 0x0FFFFFFFu);

            std::vector<std::uint8_t> root_data(512);
            CHECK(volume.read(result.plan.info.data_offset, root_data.data(),
                              root_data.size(), error));
            std::vector<booteable::test::ParsedEntry> entries;
            CHECK(booteable::test::parse_directory(root_data, entries, error));
            CHECK(!entries.empty());
            if (!entries.empty()) {
                CHECK_EQ(entries.front().attributes, std::uint8_t{0x08});
            }
            const booteable::test::ParsedEntry* readme_entry =
                booteable::test::find_entry(entries, "README");
            const booteable::test::ParsedEntry* dir_entry =
                booteable::test::find_entry(entries, "dir");
            CHECK(readme_entry != nullptr);
            CHECK(dir_entry != nullptr);
            if (readme_entry != nullptr) {
                CHECK_EQ(readme_entry->attributes, std::uint8_t{0x20});
                CHECK_EQ(readme_entry->size, 10u);
                CHECK_EQ(readme_entry->first_cluster, readme->first_cluster);
            }
            if (dir_entry != nullptr) {
                CHECK_EQ(dir_entry->attributes, std::uint8_t{0x10});
                CHECK_EQ(dir_entry->first_cluster, dir->first_cluster);
            }

            std::vector<std::uint8_t> dir_data(512);
            CHECK(volume.read(
                result.plan.info.data_offset +
                    (static_cast<std::uint64_t>(dir->first_cluster) - 2) * 512,
                dir_data.data(), dir_data.size(), error));
            std::vector<booteable::test::ParsedEntry> dir_entries;
            CHECK(booteable::test::parse_directory(dir_data, dir_entries,
                                                    error));
            const booteable::test::ParsedEntry* dot =
                booteable::test::find_entry(dir_entries, ".");
            const booteable::test::ParsedEntry* dotdot =
                booteable::test::find_entry(dir_entries, "..");
            CHECK(dot != nullptr);
            CHECK(dotdot != nullptr);
            if (dot != nullptr) {
                CHECK_EQ(dot->first_cluster, dir->first_cluster);
            }
            if (dotdot != nullptr) {
                CHECK_EQ(dotdot->first_cluster, 0u);
            }
            const booteable::test::ParsedEntry* data_entry =
                booteable::test::find_entry(dir_entries, "data.bin");
            const booteable::test::ParsedEntry* long_entry =
                booteable::test::find_entry(dir_entries,
                                            "long-file-name.txt");
            CHECK(data_entry != nullptr);
            CHECK(long_entry != nullptr);
            if (data_entry != nullptr) {
                CHECK_EQ(data_entry->size, 2000u);
                CHECK_EQ(data_entry->first_cluster, data->first_cluster);
            }
            if (long_entry != nullptr) {
                CHECK(long_entry->has_long_name);
                CHECK_EQ(long_entry->size, 700u);
                CHECK_EQ(long_entry->first_cluster, long_file->first_cluster);
            }

            std::vector<std::uint8_t> readme_data(512);
            CHECK(volume.read(
                result.plan.info.data_offset +
                    (static_cast<std::uint64_t>(readme->first_cluster) - 2) *
                        512,
                readme_data.data(), readme_data.size(), error));
            CHECK(std::equal(fixture.files.at("README").begin(),
                             fixture.files.at("README").end(),
                             readme_data.begin()));
            CHECK(all_value(std::vector<std::uint8_t>(
                                readme_data.begin() + 10, readme_data.end()),
                            0));

            std::vector<std::uint8_t> file_data(2048);
            CHECK(volume.read(
                result.plan.info.data_offset +
                    (static_cast<std::uint64_t>(data->first_cluster) - 2) * 512,
                file_data.data(), file_data.size(), error));
            CHECK(std::equal(fixture.files.at("dir/data.bin").begin(),
                             fixture.files.at("dir/data.bin").end(),
                             file_data.begin()));
            CHECK(all_value(std::vector<std::uint8_t>(
                                file_data.begin() + 2000, file_data.end()),
                            0));
        }
    }

    {
        // Rápido conserva los clústeres libres; completo los pone a cero.
        const booteable::FatVolumeSpec spec = make_spec(40ull * kMib);
        const Fixture fixture =
            make_fixture({{"README", 10}, {"dir/data.bin", 2000}});

        booteable::test::TempVolume quick("booteable-wp10-fat32-quick.img");
        std::string error;
        CHECK(quick.create(spec.volume_bytes, error));
        CHECK(quick.prefill(0xAA, error));
        booteable::FatBuildResult quick_result;
        CHECK(booteable::build_fat_volume(
            spec, fixture.tree, booteable::test::make_source(fixture.files),
            make_sink(quick), {}, quick_result));
        CHECK(quick_result.ok);
        const std::uint32_t free_cluster =
            2u + quick_result.plan.info.used_clusters;
        CHECK(free_cluster <= quick_result.plan.info.cluster_count + 1);
        std::vector<std::uint8_t> free_data(512);
        CHECK(quick.read(
            quick_result.plan.info.data_offset +
                (static_cast<std::uint64_t>(free_cluster) - 2) * 512,
            free_data.data(), free_data.size(), error));
        CHECK(all_value(free_data, 0xAA));

        booteable::FatVolumeSpec full_spec = spec;
        full_spec.quick = false;
        booteable::test::TempVolume full("booteable-wp10-fat32-full.img");
        CHECK(full.create(spec.volume_bytes, error));
        CHECK(full.prefill(0xAA, error));
        std::vector<std::pair<std::uint64_t, std::uint64_t>> progress;
        booteable::FatBuildHooks hooks;
        hooks.progress = [&progress](std::uint64_t done, std::uint64_t total) {
            progress.emplace_back(done, total);
            return true;
        };
        booteable::FatBuildResult full_result;
        CHECK(booteable::build_fat_volume(
            full_spec, fixture.tree, booteable::test::make_source(fixture.files),
            make_sink(full), hooks, full_result));
        CHECK(full_result.ok);
        CHECK(!progress.empty());
        if (!progress.empty()) {
            CHECK(progress.back().first == progress.back().second);
            CHECK(progress.back().second > 0);
        }
        for (std::size_t index = 1; index < progress.size(); ++index) {
            CHECK(progress[index].first >= progress[index - 1].first);
            CHECK(progress[index].second == progress[0].second);
        }
        CHECK(full.read(
            full_result.plan.info.data_offset +
                (static_cast<std::uint64_t>(free_cluster) - 2) * 512,
            free_data.data(), free_data.size(), error));
        CHECK(all_value(free_data, 0));
    }

    {
        // Cancelación durante el formato completo.
        const booteable::FatVolumeSpec spec = make_spec(40ull * kMib);
        const Fixture fixture = make_fixture({{"README", 10}});
        booteable::test::TempVolume volume("booteable-wp10-fat32-cancel.img");
        std::string error;
        CHECK(volume.create(spec.volume_bytes, error));
        booteable::FatVolumeSpec full_spec = spec;
        full_spec.quick = false;
        booteable::FatBuildHooks hooks;
        hooks.progress = [](std::uint64_t done, std::uint64_t) {
            return done < 1024ull * 1024ull;
        };
        booteable::FatBuildResult result;
        CHECK(!booteable::build_fat_volume(
            full_spec, fixture.tree,
            booteable::test::make_source(fixture.files), make_sink(volume),
            hooks, result));
        CHECK(result.cancelled);
        CHECK(contains(result.error, "cancelada"));
    }

    {
        // Dos builds de la misma entrada son idénticos.
        const booteable::FatVolumeSpec spec = make_spec(40ull * kMib);
        const Fixture fixture =
            make_fixture({{"README", 10}, {"dir/data.bin", 2000}});
        booteable::test::TempVolume first("booteable-wp10-fat32-a.img");
        booteable::test::TempVolume second("booteable-wp10-fat32-b.img");
        std::string error;
        CHECK(first.create(spec.volume_bytes, error));
        CHECK(second.create(spec.volume_bytes, error));
        booteable::FatBuildResult first_result;
        booteable::FatBuildResult second_result;
        CHECK(booteable::build_fat_volume(
            spec, fixture.tree, booteable::test::make_source(fixture.files),
            make_sink(first), {}, first_result));
        CHECK(booteable::build_fat_volume(
            spec, fixture.tree, booteable::test::make_source(fixture.files),
            make_sink(second), {}, second_result));
        std::string first_hash;
        std::string second_hash;
        CHECK(first.hash(first_hash, error));
        CHECK(second.hash(second_hash, error));
        CHECK_EQ(first_hash, second_hash);
        CHECK_EQ(first_result.plan.info.used_clusters,
                 second_result.plan.info.used_clusters);
    }

    {
        // Un SHA-256 declarado que no coincide con el contenido se rechaza.
        const booteable::FatVolumeSpec spec = make_spec(40ull * kMib);
        const std::vector<std::uint8_t> content =
            booteable::test::make_content(100);
        booteable::MediaFile file =
            booteable::test::make_media_file("bad-hash.bin", content);
        file.sha256 = std::string(64, '0');
        const booteable::FileTree tree =
            booteable::build_file_tree({file}).tree;
        booteable::test::FileMap files{{"bad-hash.bin", content}};
        booteable::test::TempVolume volume("booteable-wp10-fat32-hash.img");
        std::string error;
        CHECK(volume.create(spec.volume_bytes, error));
        booteable::FatBuildResult result;
        CHECK(!booteable::build_fat_volume(
            spec, tree, booteable::test::make_source(files), make_sink(volume),
            {}, result));
        CHECK(contains(result.error, "SHA-256"));
    }

    {
        // Sector de 4096: el BPB y el FSInfo usan el sector lógico elegido.
        const booteable::FatVolumeSpec spec = make_spec(260ull * kMib, 4096);
        const Fixture fixture = make_fixture({{"EFI/BOOT/BOOTX64.EFI", 1000}});
        booteable::test::TempVolume volume("booteable-wp10-fat32-4kn.img");
        std::string error;
        CHECK(volume.create(spec.volume_bytes, error));
        booteable::FatBuildResult result;
        CHECK(booteable::build_fat_volume(
            spec, fixture.tree, booteable::test::make_source(fixture.files),
            make_sink(volume), {}, result));
        CHECK(result.ok);
        std::vector<std::uint8_t> boot(4096);
        CHECK(volume.read(0, boot.data(), boot.size(), error));
        CHECK_EQ(booteable::read_le16(boot.data() + 11), 4096u);
        CHECK_EQ(booteable::read_le32(boot.data() + 36),
                 result.plan.info.fat_sectors);
        CHECK_EQ(booteable::read_le32(boot.data() + 44), 2u);
        CHECK_EQ(booteable::read_le16(boot.data() + 48), 1u);
        CHECK_EQ(booteable::read_le16(boot.data() + 50), 6u);
        CHECK_EQ(boot[510], 0x55u);
        CHECK_EQ(boot[511], 0xAAu);
        std::vector<std::uint8_t> fsinfo(4096);
        CHECK(volume.read(4096, fsinfo.data(), fsinfo.size(), error));
        CHECK_EQ(booteable::read_le32(fsinfo.data()), 0x41615252u);
    }

    {
        // El verificador acepta el volumen recién construido.
        const booteable::FatVolumeSpec spec = make_spec(40ull * kMib);
        const Fixture fixture =
            make_fixture({{"README", 10}, {"dir/data.bin", 2000}});
        booteable::test::TempVolume volume("booteable-wp10-fat32-verify.img");
        std::string error;
        CHECK(volume.create(spec.volume_bytes, error));
        booteable::FatBuildResult built;
        CHECK(booteable::build_fat_volume(
            spec, fixture.tree, booteable::test::make_source(fixture.files),
            make_sink(volume), {}, built));
        booteable::FatVerifyReport report;
        CHECK(booteable::verify_fat_volume(spec, fixture.tree,
                                            make_reader(volume), report));
        CHECK(report.ok);
        CHECK_EQ(report.info.cluster_bytes, built.plan.info.cluster_bytes);
        CHECK_EQ(report.info.fat_sectors, built.plan.info.fat_sectors);
    }

    {
        // Corrupción de BPB, FSInfo, respaldo, FAT, directorio, LFN y datos.
        const booteable::FatVolumeSpec spec = make_spec(40ull * kMib);
        const Fixture fixture =
            make_fixture({{"README", 10}, {"dir/data.bin", 2000},
                          {"dir/long-file-name.txt", 700}});
        booteable::FatVolumePlan plan;
        std::string plan_error;
        CHECK(booteable::plan_fat_volume(spec, fixture.tree, plan, plan_error));
        const booteable::FileTreeNode* readme =
            booteable::find_file_node(plan.tree, "README");
        const booteable::FileTreeNode* dir =
            booteable::find_file_node(plan.tree, "dir");
        CHECK(readme != nullptr);
        CHECK(dir != nullptr);
        if (readme == nullptr || dir == nullptr) {
            return;
        }

        const auto build_clean = [&spec, &fixture](
                                     booteable::test::TempVolume& volume) {
            std::string error;
            if (!volume.create(spec.volume_bytes, error)) {
                return false;
            }
            booteable::FatBuildResult built;
            return booteable::build_fat_volume(
                spec, fixture.tree,
                booteable::test::make_source(fixture.files),
                make_sink(volume), {}, built);
        };

        {
            booteable::test::TempVolume volume(
                "booteable-wp10-fat32-bad-bpb.img");
            CHECK(build_clean(volume));
            const std::uint8_t value = 0;
            CHECK(volume.write(21, &value, 1, plan_error));
            booteable::FatVerifyReport report;
            CHECK(!booteable::verify_fat_volume(spec, fixture.tree,
                                                 make_reader(volume), report));
            CHECK(contains(report.error, "medio"));
        }
        {
            booteable::test::TempVolume volume(
                "booteable-wp10-fat32-bad-fsinfo.img");
            CHECK(build_clean(volume));
            const std::uint32_t value = 0;
            CHECK(volume.write(512 + 488, &value, sizeof(value), plan_error));
            booteable::FatVerifyReport report;
            CHECK(!booteable::verify_fat_volume(spec, fixture.tree,
                                                 make_reader(volume), report));
            CHECK(contains(report.error, "FSInfo"));
        }
        {
            booteable::test::TempVolume volume(
                "booteable-wp10-fat32-bad-backup.img");
            CHECK(build_clean(volume));
            const std::uint8_t value = 0;
            CHECK(volume.write(6ull * 512, &value, 1, plan_error));
            booteable::FatVerifyReport report;
            CHECK(!booteable::verify_fat_volume(spec, fixture.tree,
                                                 make_reader(volume), report));
            CHECK(contains(report.error, "boot sector"));
        }
        {
            booteable::test::TempVolume volume(
                "booteable-wp10-fat32-bad-fat.img");
            CHECK(build_clean(volume));
            const std::uint8_t value = 0;
            CHECK(volume.write(plan.info.fat_offset + 8, &value, 1,
                               plan_error));
            booteable::FatVerifyReport report;
            CHECK(!booteable::verify_fat_volume(spec, fixture.tree,
                                                 make_reader(volume), report));
            CHECK(!report.ok);
        }
        {
            booteable::test::TempVolume volume(
                "booteable-wp10-fat32-bad-dir.img");
            CHECK(build_clean(volume));
            const std::uint8_t value = 0xFF;
            CHECK(volume.write(plan.info.data_offset + 32, &value, 1,
                               plan_error));
            booteable::FatVerifyReport report;
            CHECK(!booteable::verify_fat_volume(spec, fixture.tree,
                                                 make_reader(volume), report));
            CHECK(!report.ok);
        }
        {
            booteable::test::TempVolume volume(
                "booteable-wp10-fat32-bad-lfn.img");
            CHECK(build_clean(volume));
            const std::uint8_t value = 0xFF;
            const std::uint64_t dir_offset =
                plan.info.data_offset +
                (static_cast<std::uint64_t>(dir->first_cluster) - 2) * 512;
            CHECK(volume.write(dir_offset + 3 * 32 + 13, &value, 1,
                               plan_error));
            booteable::FatVerifyReport report;
            CHECK(!booteable::verify_fat_volume(spec, fixture.tree,
                                                 make_reader(volume), report));
            CHECK(contains(report.error, "checksum"));
        }
        {
            booteable::test::TempVolume volume(
                "booteable-wp10-fat32-bad-data.img");
            CHECK(build_clean(volume));
            const std::uint8_t value = 0;
            const std::uint64_t offset =
                plan.info.data_offset +
                (static_cast<std::uint64_t>(readme->first_cluster) - 2) * 512;
            CHECK(volume.write(offset, &value, 1, plan_error));
            booteable::FatVerifyReport report;
            CHECK(!booteable::verify_fat_volume(spec, fixture.tree,
                                                 make_reader(volume), report));
            CHECK(contains(report.error, "SHA-256"));
        }
    }
}
