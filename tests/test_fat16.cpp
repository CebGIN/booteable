#include "fs/FatLayout.hpp"

#include <cstdint>
#include <string>
#include <vector>

#include "TestHarness.hpp"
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
    spec.fs = booteable::FileSystemKind::Fat16;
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

} // namespace

void run_fat16_tests() {
    using booteable::FatVolumeInfo;
    using booteable::FatVolumePlan;

    {
        const booteable::FatVolumeSpec spec = make_spec(4ull * kMib);
        FatVolumeInfo info;
        std::string error;
        CHECK(booteable::compute_fat_geometry(spec, info, error));
        CHECK(info.fs == booteable::FileSystemKind::Fat16);
        CHECK_EQ(info.sector_size, 512u);
        CHECK_EQ(info.cluster_bytes, 512u);
        CHECK_EQ(info.cluster_sectors, 1u);
        CHECK_EQ(info.reserved_sectors, 32u);
        CHECK_EQ(info.fat_count, 2u);
        CHECK_EQ(info.root_entries, 512u);
        CHECK_EQ(info.total_sectors, 8192ull);
        CHECK_EQ(info.root_dir_sectors, 32ull);
        CHECK(info.cluster_count >= 4085u);
        CHECK(info.cluster_count <= 65524u);
        CHECK_EQ(info.first_data_sector,
                 32ull + 2ull * info.fat_sectors + 32ull);
        CHECK_EQ(info.fat_offset, 32ull * 512ull);
        CHECK_EQ(info.root_offset,
                 (32ull + 2ull * info.fat_sectors) * 512ull);
        CHECK_EQ(info.data_offset, info.first_data_sector * 512ull);
        CHECK(!info.uses_fsinfo);
        CHECK_EQ(info.volume_bytes, 4ull * kMib);
    }

    {
        FatVolumeInfo info;
        std::string error;
        CHECK(!booteable::compute_fat_geometry(make_spec(1ull * kMib), info,
                                                error));
        CHECK(contains(error, "FAT16"));
        CHECK(!booteable::compute_fat_geometry(make_spec(5ull * kGib), info,
                                                error));
        CHECK(contains(error, "FAT16"));
    }

    {
        const booteable::FatVolumeSpec spec =
            make_spec(16ull * kMib, 512, 2048);
        FatVolumeInfo info;
        std::string error;
        CHECK(booteable::compute_fat_geometry(spec, info, error));
        CHECK_EQ(info.cluster_bytes, 2048u);
        CHECK_EQ(info.cluster_sectors, 4u);
        CHECK(info.cluster_count >= 4085u);

        CHECK(!booteable::compute_fat_geometry(make_spec(16ull * kMib, 512, 1000),
                                                info, error));
        CHECK(contains(error, "potencia"));
        CHECK(!booteable::compute_fat_geometry(make_spec(16ull * kMib, 512, 131072),
                                                info, error));
        CHECK(contains(error, "potencia"));
        CHECK(!booteable::compute_fat_geometry(make_spec(32ull * kMib, 4096, 256),
                                                info, error));
        CHECK(contains(error, "potencia"));
    }

    {
        const booteable::FatVolumeSpec spec = make_spec(32ull * kMib, 4096);
        FatVolumeInfo info;
        std::string error;
        CHECK(booteable::compute_fat_geometry(spec, info, error));
        CHECK_EQ(info.sector_size, 4096u);
        CHECK_EQ(info.cluster_bytes, 4096u);
        CHECK_EQ(info.root_dir_sectors, 4ull);
        CHECK_EQ(info.total_sectors, 8192ull);
        CHECK_EQ(info.first_data_sector,
                 32ull + 2ull * info.fat_sectors + 4ull);
        CHECK(info.cluster_count >= 4085u);
    }

    {
        const booteable::FatVolumeSpec spec = make_spec(4ull * kMib);
        FatVolumePlan plan;
        std::string error;
        const booteable::FileTree empty = make_tree({});
        CHECK(booteable::plan_fat_volume(spec, empty, plan, error));
        CHECK_EQ(plan.tree.root.first_cluster, 0u);
        CHECK_EQ(plan.info.used_clusters, 0u);
        CHECK_EQ(plan.free_clusters, plan.info.cluster_count);
        CHECK_EQ(plan.next_free_cluster, 2u);
        CHECK_EQ(plan.data_bytes, 0ull);
    }

    {
        const booteable::FatVolumeSpec spec = make_spec(4ull * kMib);
        const booteable::FileTree tree = make_tree(
            {make_file("one.bin", 1000), make_file("dir/two.bin", 2000)});
        FatVolumePlan plan;
        std::string error;
        CHECK(booteable::plan_fat_volume(spec, tree, plan, error));
        CHECK_EQ(plan.data_bytes, 3000ull);
        CHECK(plan.info.used_clusters > 0u);
        CHECK_EQ(plan.free_clusters,
                 plan.info.cluster_count - plan.info.used_clusters);
        CHECK_EQ(plan.next_free_cluster, 2u + plan.info.used_clusters);
        const booteable::FileTreeNode* dir = booteable::find_file_node(plan.tree, "dir");
        CHECK(dir != nullptr);
        if (dir != nullptr) {
            CHECK(dir->first_cluster >= 2u);
        }
    }

    {
        std::vector<booteable::MediaFile> files;
        for (int index = 0; index < 520; ++index) {
            files.push_back(make_file("file" + std::to_string(index)));
        }
        const booteable::FileTree tree = make_tree(files);
        FatVolumePlan plan;
        std::string error;
        CHECK(!booteable::plan_fat_volume(make_spec(4ull * kMib), tree, plan,
                                           error));
        CHECK(contains(error, "raíz"));
    }

    {
        const booteable::FileTree tree =
            make_tree({make_file("too-big.bin", 0x100000000ull)});
        FatVolumePlan plan;
        std::string error;
        CHECK(!booteable::plan_fat_volume(make_spec(4ull * kMib), tree, plan,
                                           error));
        CHECK(contains(error, "4 GiB − 1"));
    }

    {
        booteable::FatVolumeSpec spec = make_spec(4ull * kMib);
        spec.volume_label = "bootlab";
        FatVolumePlan plan;
        std::string error;
        CHECK(!booteable::plan_fat_volume(spec, make_tree({}), plan, error));
        CHECK(contains(error, "mayúsculas"));
    }

    {
        const booteable::FatVolumeSpec spec = make_spec(4ull * kMib);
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
}
