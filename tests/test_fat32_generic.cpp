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
}
