#include "iso/Iso9660.hpp"

#include <string>
#include <vector>

#include "IsoFixture.hpp"
#include "TestHarness.hpp"

namespace {

using booteable::Iso9660;
using booteable::IsoInfo;
using booteable::test::build_iso;
using booteable::test::IsoFixtureOptions;
using booteable::test::MemoryImage;

bool has_path(const IsoInfo& info, const std::string& path) {
    for (const booteable::IsoEntry& entry : info.files) {
        if (entry.path == path) {
            return true;
        }
    }
    return false;
}

bool contains(const std::string& text, const std::string& needle) {
    return text.find(needle) != std::string::npos;
}

IsoInfo parse(const MemoryImage& image, std::string& error) {
    Iso9660 iso;
    CHECK(iso.parse(image, error));
    return iso.info();
}

} // namespace

void run_iso9660_tests() {
    {
        IsoFixtureOptions options;
        options.joliet = false;
        options.rock_ridge = false;
        options.bios = false;
        options.uefi = false;
        MemoryImage image;
        std::string error;
        CHECK(build_iso(image, options, error));
        const IsoInfo info = parse(image, error);
        CHECK(info.present);
        CHECK_EQ(info.volume_label, std::string("TESTISO"));
        CHECK(!info.joliet);
        CHECK(!info.rock_ridge);
        CHECK_EQ(info.boot_catalog_lba, 0ull);
        CHECK(info.files.size() >= 6);
        CHECK(has_path(info, "EFI/BOOT/BOOTX64.EFI"));
        CHECK(has_path(info, "ISOLINUX/ISOLINUX.BIN"));
        CHECK(has_path(info, "README.TXT"));
    }

    {
        IsoFixtureOptions options;
        options.joliet = true;
        options.rock_ridge = false;
        options.bios = false;
        options.uefi = false;
        MemoryImage image;
        std::string error;
        CHECK(build_iso(image, options, error));
        const IsoInfo info = parse(image, error);
        CHECK(info.present);
        CHECK(info.joliet);
        CHECK(!info.rock_ridge);
        CHECK(has_path(info, "efi/boot/bootx64.efi"));
        CHECK(has_path(info, "isolinux/isolinux.bin"));
        CHECK(has_path(info, "readme.txt"));
    }

    {
        IsoFixtureOptions options;
        options.joliet = true;
        options.rock_ridge = true;
        options.bios = false;
        options.uefi = false;
        MemoryImage image;
        std::string error;
        CHECK(build_iso(image, options, error));
        const IsoInfo info = parse(image, error);
        CHECK(info.present);
        CHECK(info.rock_ridge);
        CHECK(has_path(info, "efi/boot/bootx64.efi"));
        CHECK(has_path(info, "isolinux/isolinux.cfg"));
    }

    {
        IsoFixtureOptions options;
        options.bios = true;
        options.uefi = true;
        MemoryImage image;
        std::string error;
        CHECK(build_iso(image, options, error));
        const IsoInfo info = parse(image, error);
        CHECK(info.present);
        CHECK_EQ(info.boot_catalog_lba, 20ull);
    }

    {
        IsoFixtureOptions options;
        options.bios = false;
        options.uefi = false;
        options.duplicate = true;
        MemoryImage image;
        std::string error;
        CHECK(build_iso(image, options, error));
        Iso9660 iso;
        CHECK(!iso.parse(image, error));
        CHECK(contains(error, "duplicada"));
    }

    {
        IsoFixtureOptions options;
        options.bios = false;
        options.uefi = false;
        options.invalid_path = true;
        MemoryImage image;
        std::string error;
        CHECK(build_iso(image, options, error));
        Iso9660 iso;
        CHECK(!iso.parse(image, error));
        CHECK(contains(error, "inválida"));
    }

    {
        IsoFixtureOptions options;
        options.bios = false;
        options.uefi = false;
        options.cycle = true;
        MemoryImage image;
        std::string error;
        CHECK(build_iso(image, options, error));
        Iso9660 iso;
        CHECK(!iso.parse(image, error));
        CHECK(contains(error, "ciclo"));
    }

    {
        MemoryImage image(64 * 2048);
        std::string error;
        const IsoInfo info = parse(image, error);
        CHECK(!info.present);
        CHECK(error.empty());
    }

    {
        MemoryImage image(1024);
        std::string error;
        Iso9660 iso;
        CHECK(!iso.parse(image, error));
        CHECK(contains(error, "pequeña"));
    }
}
