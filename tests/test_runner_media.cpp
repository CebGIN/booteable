#include <algorithm>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "IsoFixture.hpp"
#include "TestHarness.hpp"
#include "app/MediaPlanner.hpp"
#include "app/PrepRunner.hpp"
#include "device/IBlockDeviceSource.hpp"
#include "image/FileImageSource.hpp"
#include "image/ImageProbe.hpp"

namespace {

using booteable::DeviceInfo;
using booteable::DeviceTransport;
using booteable::IBlockDeviceSource;
using booteable::ImageInfo;
using booteable::MediaConfig;
using booteable::MediaFile;
using booteable::MediaPlanResult;
using booteable::PrepOutcome;
using booteable::PrepProgress;
using booteable::PrepResult;
using booteable::PrepStage;
using booteable::PrepRunner;
using booteable::SystemContext;

std::filesystem::path temp_path(const std::string& name) {
    const std::filesystem::path path =
        std::filesystem::temp_directory_path() / name;
    std::error_code ignored;
    std::filesystem::remove(path, ignored);
    return path;
}

class FakeSource final : public IBlockDeviceSource {
public:
    explicit FakeSource(DeviceInfo device) : device_(std::move(device)) {}

    std::vector<DeviceInfo> list() override { return {device_}; }

    std::optional<DeviceInfo> refresh(const std::string& path) override {
        if (path == device_.path) {
            return device_;
        }
        return std::nullopt;
    }

    SystemContext system_context() override { return SystemContext{}; }

private:
    DeviceInfo device_;
};

DeviceInfo file_device(const std::filesystem::path& path,
                       std::uint64_t size_bytes) {
    DeviceInfo device;
    device.path = path.string();
    device.by_id = "/dev/disk/by-id/usb-RUNNER_TEST_0001";
    device.model = "Runner test";
    device.serial = "RUNNER-TEST";
    device.size_bytes = size_bytes;
    device.logical_sector = 512;
    device.removable = true;
    device.transport = DeviceTransport::Usb;
    device.dev_id = "8:32";
    return device;
}

void create_file(const std::filesystem::path& path, std::uint64_t bytes,
                 bool fill = false) {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (fill) {
        std::vector<char> chunk(4096);
        std::uint64_t done = 0;
        while (done < bytes) {
            for (std::size_t index = 0; index < chunk.size(); ++index) {
                chunk[index] = static_cast<char>((done + index) % 251);
            }
            const std::size_t take = static_cast<std::size_t>(
                std::min<std::uint64_t>(chunk.size(), bytes - done));
            output.write(chunk.data(), static_cast<std::streamsize>(take));
            done += take;
        }
    } else {
        output.seekp(static_cast<std::streamoff>(bytes - 1));
        output.write("\0", 1);
    }
}

bool all_zero(const std::filesystem::path& path, std::uint64_t bytes) {
    std::ifstream input(path, std::ios::binary);
    std::vector<char> chunk(8192, 1);
    std::uint64_t done = 0;
    while (done < bytes) {
        const std::size_t take = static_cast<std::size_t>(
            std::min<std::uint64_t>(chunk.size(), bytes - done));
        input.read(chunk.data(), static_cast<std::streamsize>(take));
        if (input.gcount() != static_cast<std::streamsize>(take)) {
            return false;
        }
        for (std::size_t index = 0; index < take; ++index) {
            if (chunk[index] != 0) {
                return false;
            }
        }
        done += take;
    }
    return true;
}

bool has_stage(const std::vector<PrepStage>& stages, PrepStage stage) {
    for (PrepStage value : stages) {
        if (value == stage) {
            return true;
        }
    }
    return false;
}

MediaConfig raw_config(const DeviceInfo& device,
                       const std::filesystem::path& image) {
    MediaConfig config;
    config.device = device;
    config.image_path = image.string();
    config.mode = booteable::PrepMode::Raw;
    config.overwrite_confirmed = true;
    return config;
}

ImageInfo raw_image(const std::filesystem::path& path, std::uint64_t bytes) {
    ImageInfo info;
    info.path = path.string();
    info.size_bytes = bytes;
    info.sector_size = 512;
    info.kind = booteable::ImageKind::Unknown;
    return info;
}

void test_raw_mode() {
    const std::uint64_t bytes = 64ull * booteable::kMib;
    const std::filesystem::path image =
        temp_path("runner-raw-source.img");
    const std::filesystem::path dest = temp_path("runner-raw-target.img");
    create_file(image, bytes, true);
    create_file(dest, bytes);

    const DeviceInfo device = file_device(dest, bytes);
    FakeSource source(device);
    PrepRunner runner(source);
    const MediaPlanResult planned =
        booteable::make_media_plan(raw_config(device, image),
                                   raw_image(image, bytes), {});
    CHECK(planned.ok);
    if (!planned.ok) {
        return;
    }

    std::atomic_bool cancel{false};
    std::vector<PrepStage> stages;
    const PrepResult result = runner.run_media(
        planned.plan, cancel, [&stages](const PrepProgress& progress) {
            stages.push_back(progress.stage);
        });

    CHECK(result.outcome == PrepOutcome::Verified);
    CHECK(result.verified);
    CHECK_EQ(result.bytes_written, bytes);
    CHECK_EQ(result.image_sha256, result.device_sha256);
    CHECK(has_stage(stages, PrepStage::Inspecting));
    CHECK(has_stage(stages, PrepStage::Validating));
    CHECK(has_stage(stages, PrepStage::Writing));
    CHECK(has_stage(stages, PrepStage::Syncing));
    CHECK(has_stage(stages, PrepStage::Verifying));
    CHECK(has_stage(stages, PrepStage::Done));

    std::filesystem::remove(image);
    std::filesystem::remove(dest);
}

void test_pause_does_not_touch_device() {
    const std::uint64_t bytes = 64ull * booteable::kMib;
    const std::filesystem::path image =
        temp_path("runner-pause-source.img");
    const std::filesystem::path dest = temp_path("runner-pause-target.img");
    create_file(image, bytes, true);
    create_file(dest, bytes);

    const DeviceInfo device = file_device(dest, bytes);
    FakeSource source(device);
    PrepRunner runner(source);
    const MediaPlanResult planned =
        booteable::make_media_plan(raw_config(device, image),
                                   raw_image(image, bytes), {});
    CHECK(planned.ok);
    if (!planned.ok) {
        return;
    }

    std::atomic_bool cancel{false};
    const PrepResult result = runner.run_media(
        planned.plan, cancel, [](const PrepProgress&) {}, []() { return false; });

    CHECK(result.outcome == PrepOutcome::Cancelled);
    CHECK(!result.verified);
    CHECK(all_zero(dest, bytes));

    std::filesystem::remove(image);
    std::filesystem::remove(dest);
}

void test_invalid_plan_does_not_open_device() {
    const std::uint64_t image_bytes = 64ull * booteable::kMib;
    const std::uint64_t device_bytes = 4ull * booteable::kMib;
    const std::filesystem::path image =
        temp_path("runner-invalid-source.img");
    const std::filesystem::path dest = temp_path("runner-invalid-target.img");
    create_file(image, image_bytes, true);
    create_file(dest, device_bytes);

    const DeviceInfo device = file_device(dest, device_bytes);
    FakeSource source(device);
    PrepRunner runner(source);
    const MediaPlanResult planned =
        booteable::make_media_plan(raw_config(device, image),
                                   raw_image(image, image_bytes), {});
    CHECK(!planned.ok);

    std::atomic_bool cancel{false};
    const PrepResult result = runner.run_media(
        planned.plan, cancel, [](const PrepProgress&) {});

    CHECK(result.outcome == PrepOutcome::InvalidTarget);
    CHECK(result.failed_stage == PrepStage::Validating);
    CHECK(all_zero(dest, device_bytes));

    std::filesystem::remove(image);
    std::filesystem::remove(dest);
}

void test_iso_extract_mode() {
    std::string error;
    booteable::test::MemoryImage iso;
    CHECK(booteable::test::build_iso(iso, booteable::test::IsoFixtureOptions{},
                                     error));
    // La fixture no trae un PE real: el provisionador exige la firma MZ antes
    // de copiar el cargador UEFI.
    const unsigned char mz[2] = {'M', 'Z'};
    iso.write_at(32ull * 2048ull, mz, sizeof(mz));

    const std::filesystem::path iso_path = temp_path("runner-media-test.iso");
    CHECK(iso.save(iso_path.string(), error));

    ImageInfo info;
    std::vector<MediaFile> files;
    {
        booteable::FileImageSource file;
        CHECK(file.open(iso_path, error));
        booteable::ImageProbe probe;
        CHECK(probe.probe(file, info, files, error));
    }
    info.path = iso_path.string();

    const std::uint64_t bytes = 128ull * booteable::kMib;
    const std::filesystem::path dest = temp_path("runner-media-target.img");
    create_file(dest, bytes);
    const DeviceInfo device = file_device(dest, bytes);

    MediaConfig config;
    config.device = device;
    config.image_path = iso_path.string();
    config.mode = booteable::PrepMode::IsoExtract;
    config.scheme = booteable::PartitionScheme::Gpt;
    config.target = booteable::FirmwareTarget::Uefi;
    config.fs = booteable::FileSystemKind::Fat32;
    config.overwrite_confirmed = true;

    const MediaPlanResult planned =
        booteable::make_media_plan(config, info, files);
    CHECK(planned.ok);
    if (!planned.ok) {
        std::filesystem::remove(iso_path);
        std::filesystem::remove(dest);
        return;
    }

    FakeSource source(device);
    PrepRunner runner(source);
    std::atomic_bool cancel{false};
    std::vector<PrepStage> stages;
    const PrepResult result = runner.run_media(
        planned.plan, cancel, [&stages](const PrepProgress& progress) {
            stages.push_back(progress.stage);
        });

    CHECK(result.outcome == PrepOutcome::Verified);
    CHECK(result.verified);
    CHECK(result.bytes_written < bytes);
    CHECK(has_stage(stages, PrepStage::Planning));
    CHECK(has_stage(stages, PrepStage::Partitioning));
    CHECK(has_stage(stages, PrepStage::Formatting));
    CHECK(has_stage(stages, PrepStage::Copying));
    CHECK(has_stage(stages, PrepStage::ConfiguringBoot));

    std::filesystem::remove(iso_path);
    std::filesystem::remove(dest);
}

} // namespace

void run_runner_media_tests() {
    test_raw_mode();
    test_pause_does_not_touch_device();
    test_invalid_plan_does_not_open_device();
    test_iso_extract_mode();
}
