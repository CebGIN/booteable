#include <iostream>
#include <string>
#include <vector>

#include "TestHarness.hpp"

bool emit_fat_fixtures(const std::string& directory);

void run_validation_tests();
void run_fake_controller_tests();
void run_boot_matrix_tests();
void run_capacity_tests();
void run_iso9660_tests();
void run_el_torito_tests();
void run_image_probe_tests();
void run_core_tests();
void run_layout_tests();
void run_gpt_tests();
void run_fat32_tests();
void run_file_tree_tests();
void run_fat16_tests();
void run_fat32_generic_tests();
void run_image_roundtrip_tests();
void run_safety_policy_tests();
void run_sysfs_source_tests();
void run_mount_manager_tests();
void run_device_writer_tests();
void run_flash_tests();
void run_prep_controller_tests();
void run_ui_flow_tests();
void run_ui_scene_tests();
void run_ui_flow_p2_tests();
void run_ui_scene_p2_tests();
void run_partition_layout_tests();
void run_media_builder_tests();
void run_boot_provisioner_tests();
void run_raw_flasher_tests();
void run_runner_media_tests();
void run_prep_controller_p2_tests();

namespace booteable::test {
int failures = 0;

void report_failure(const char* file, int line, const std::string& message) {
    ++failures;
    std::cerr << file << ':' << line << ": " << message << '\n';
}
} // namespace booteable::test

namespace {

struct Suite {
    const char* name;
    void (*run)();
};

const Suite kSuites[] = {
    {"validation", &run_validation_tests},
    {"fake_controller", &run_fake_controller_tests},
    {"boot_matrix", &run_boot_matrix_tests},
    {"capacity", &run_capacity_tests},
    {"iso9660", &run_iso9660_tests},
    {"el_torito", &run_el_torito_tests},
    {"image_probe", &run_image_probe_tests},
    {"core", &run_core_tests},
    {"layout", &run_layout_tests},
    {"gpt", &run_gpt_tests},
    {"fat32", &run_fat32_tests},
    {"file_tree", &run_file_tree_tests},
    {"fat16", &run_fat16_tests},
    {"fat32_generic", &run_fat32_generic_tests},
    {"image_roundtrip", &run_image_roundtrip_tests},
    {"safety_policy", &run_safety_policy_tests},
    {"sysfs_source", &run_sysfs_source_tests},
    {"mount_manager", &run_mount_manager_tests},
    {"device_writer", &run_device_writer_tests},
    {"flash", &run_flash_tests},
    {"prep_controller", &run_prep_controller_tests},
    {"ui_flow", &run_ui_flow_tests},
    {"ui_scene", &run_ui_scene_tests},
    {"ui_flow_p2", &run_ui_flow_p2_tests},
    {"ui_scene_p2", &run_ui_scene_p2_tests},
    {"partition_layout", &run_partition_layout_tests},
    {"media_builder", &run_media_builder_tests},
    {"boot_provisioner", &run_boot_provisioner_tests},
    {"raw_flasher", &run_raw_flasher_tests},
    {"runner_media", &run_runner_media_tests},
    {"prep_controller_p2", &run_prep_controller_p2_tests},
};

void print_suites() {
    std::cerr << "Suites disponibles:\n";
    for (const Suite& suite : kSuites) {
        std::cerr << "  " << suite.name << '\n';
    }
}

const Suite* find_suite(const std::string& name) {
    for (const Suite& suite : kSuites) {
        if (name == suite.name) {
            return &suite;
        }
    }
    return nullptr;
}

} // namespace

int main(int argc, char** argv) {
    if (argc == 3 && std::string(argv[1]) == "--emit-fat-fixtures") {
        return emit_fat_fixtures(argv[2]) ? 0 : 1;
    }

    std::vector<const Suite*> selected;

    if (argc == 1) {
        for (const Suite& suite : kSuites) {
            selected.push_back(&suite);
        }
    } else {
        for (int index = 1; index < argc; ++index) {
            const Suite* suite = find_suite(argv[index]);
            if (suite == nullptr) {
                std::cerr << "Suite desconocida: " << argv[index] << '\n';
                print_suites();
                return 2;
            }
            selected.push_back(suite);
        }
    }

    for (const Suite* suite : selected) {
        suite->run();
    }

    if (booteable::test::failures != 0) {
        std::cerr << booteable::test::failures << " comprobación(es) fallaron.\n";
        return 1;
    }
    std::cout << "Todas las comprobaciones pasaron.\n";
    return 0;
}
