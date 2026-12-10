#include "iso/ElTorito.hpp"

#include <string>
#include <vector>

#include "iso/Iso9660.hpp"
#include "IsoFixture.hpp"
#include "TestHarness.hpp"

namespace {

using booteable::ElTorito;
using booteable::ElToritoInfo;
using booteable::ElToritoPlatform;
using booteable::Iso9660;
using booteable::test::build_iso;
using booteable::test::IsoFixtureOptions;
using booteable::test::MemoryImage;

bool contains(const std::string& text, const std::string& needle) {
    return text.find(needle) != std::string::npos;
}

std::uint64_t catalog_of(const MemoryImage& image, std::string& error) {
    Iso9660 iso;
    if (!iso.parse(image, error)) {
        return 0;
    }
    return iso.info().boot_catalog_lba;
}

ElToritoInfo parse(const MemoryImage& image, std::uint64_t lba,
                   std::string& error) {
    ElTorito entry;
    CHECK(entry.parse(image, lba, error));
    return entry.info();
}

} // namespace

void run_el_torito_tests() {
    {
        IsoFixtureOptions options;
        options.bios = true;
        options.uefi = false;
        MemoryImage image;
        std::string error;
        CHECK(build_iso(image, options, error));
        const ElToritoInfo info = parse(image, catalog_of(image, error), error);
        CHECK(info.present);
        CHECK_EQ(info.entries.size(), 1ull);
        CHECK(info.entries.size() == 1 &&
              info.entries[0].platform == ElToritoPlatform::Bios);
        CHECK(info.entries.size() == 1 && info.entries[0].image_lba == 21ull);
        CHECK(info.entries.size() == 1 && info.entries[0].media_type == 0);
    }

    {
        IsoFixtureOptions options;
        options.bios = false;
        options.uefi = true;
        MemoryImage image;
        std::string error;
        CHECK(build_iso(image, options, error));
        const ElToritoInfo info = parse(image, catalog_of(image, error), error);
        CHECK(info.present);
        CHECK_EQ(info.entries.size(), 1ull);
        CHECK(info.entries.size() == 1 &&
              info.entries[0].platform == ElToritoPlatform::Uefi);
    }

    {
        IsoFixtureOptions options;
        options.bios = true;
        options.uefi = true;
        MemoryImage image;
        std::string error;
        CHECK(build_iso(image, options, error));
        const ElToritoInfo info = parse(image, catalog_of(image, error), error);
        CHECK(info.present);
        CHECK_EQ(info.entries.size(), 2ull);
        CHECK(info.entries.size() == 2 &&
              info.entries[0].platform == ElToritoPlatform::Bios);
        CHECK(info.entries.size() == 2 &&
              info.entries[1].platform == ElToritoPlatform::Uefi);
    }

    {
        IsoFixtureOptions options;
        options.corrupt_checksum = true;
        MemoryImage image;
        std::string error;
        CHECK(build_iso(image, options, error));
        ElTorito entry;
        CHECK(!entry.parse(image, catalog_of(image, error), error));
        CHECK(contains(error, "checksum"));
    }

    {
        MemoryImage image(64 * 2048);
        std::string error;
        ElTorito entry;
        CHECK(!entry.parse(image, 0, error));
        CHECK(contains(error, "catálogo"));
        error.clear();
        CHECK(!entry.parse(image, 100000, error));
        CHECK(contains(error, "fuera"));
    }
}
