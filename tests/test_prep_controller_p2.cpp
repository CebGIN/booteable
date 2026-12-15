#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <optional>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

#include "TestHarness.hpp"
#include "app/PrepController.hpp"
#include "app/PrepRunner.hpp"
#include "device/IBlockDeviceSource.hpp"

namespace {

using booteable::DeviceInfo;
using booteable::DeviceTransport;
using booteable::IPrepRunner;
using booteable::MediaConfig;
using booteable::MediaPlan;
using booteable::PrepConfig;
using booteable::PrepController;
using booteable::PrepOutcome;
using booteable::PrepProgress;
using booteable::PrepResult;
using booteable::PrepStage;
using booteable::SystemContext;

class FakeSource final : public booteable::IBlockDeviceSource {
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

class FakeRunner final : public IPrepRunner {
public:
    std::atomic<int> runs{0};
    std::atomic<int> media_runs{0};
    bool cancel_in_wait = false;
    bool incomplete = false;

    PrepResult run(const PrepConfig&, const std::atomic_bool&,
                   const std::function<void(const PrepProgress&)>&,
                   IPrepRunner::WaitBeforeWrite) override {
        ++runs;
        return verified("flujo integrado");
    }

    PrepResult run_media(const MediaPlan& plan, const std::atomic_bool&,
                         const std::function<void(const PrepProgress&)>&,
                         IPrepRunner::WaitBeforeWrite wait) override {
        ++media_runs;
        last_mode = plan.config.mode;
        if (cancel_in_wait && wait && !wait()) {
            PrepResult result;
            result.outcome = PrepOutcome::Cancelled;
            result.failed_stage = PrepStage::Building;
            result.message = "Cancelado antes de escribir.";
            return result;
        }
        if (incomplete) {
            PrepResult result;
            result.outcome = PrepOutcome::Incomplete;
            result.failed_stage = PrepStage::Writing;
            result.message = "Cancelado durante la escritura.";
            result.bytes_written = 1024;
            return result;
        }
        return verified("medio verificado");
    }

    booteable::ImageBuildResult build_image(
        const PrepConfig&, const std::filesystem::path&) override {
        booteable::ImageBuildResult result;
        result.ok = true;
        return result;
    }

    std::optional<booteable::PrepMode> last_mode;

private:
    static PrepResult verified(const std::string& message) {
        PrepResult result;
        result.outcome = PrepOutcome::Verified;
        result.failed_stage = PrepStage::Idle;
        result.message = message;
        result.verified = true;
        result.synchronized = true;
        return result;
    }
};

std::filesystem::path temp_path(const std::string& name) {
    const std::filesystem::path path =
        std::filesystem::temp_directory_path() / name;
    std::error_code ignored;
    std::filesystem::remove(path, ignored);
    return path;
}

DeviceInfo device_info() {
    DeviceInfo device;
    device.path = "/dev/sdb";
    device.by_id = "/dev/disk/by-id/usb-Test_0001";
    device.model = "Test USB";
    device.serial = "TEST0001";
    device.size_bytes = 128ull * booteable::kMib;
    device.logical_sector = 512;
    device.removable = true;
    device.transport = DeviceTransport::Usb;
    return device;
}

std::filesystem::path make_image(const std::string& name) {
    const std::filesystem::path path = temp_path(name);
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    const std::vector<char> chunk(4096, 0x5A);
    for (int index = 0; index < 256; ++index) {
        output.write(chunk.data(), static_cast<std::streamsize>(chunk.size()));
    }
    return path;
}

MediaConfig media_config(const std::filesystem::path& image,
                         booteable::PrepMode mode = booteable::PrepMode::Raw) {
    MediaConfig config;
    config.device = device_info();
    config.image_path = image.string();
    config.mode = mode;
    config.scheme = booteable::PartitionScheme::Gpt;
    config.target = booteable::FirmwareTarget::Uefi;
    config.fs = booteable::FileSystemKind::Fat32;
    config.overwrite_confirmed = true;
    return config;
}

template <typename Predicate>
bool wait_for(Predicate predicate, int milliseconds = 3000) {
    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(milliseconds);
    while (std::chrono::steady_clock::now() < deadline) {
        if (predicate()) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return predicate();
}

void test_start_media_dispatches_run_media() {
    const std::filesystem::path image = make_image("p2-controller-image.img");
    FakeSource source(device_info());
    FakeRunner runner;
    PrepController controller(source, runner, {}, [] { return true; });

    CHECK(controller.start_media(media_config(image)));
    CHECK(wait_for([&controller] { return !controller.running(); }));
    CHECK_EQ(runner.media_runs.load(), 1);
    CHECK_EQ(runner.runs.load(), 0);
    CHECK(runner.last_mode.has_value());
    CHECK(*runner.last_mode == booteable::PrepMode::Raw);
    CHECK(controller.result().outcome == PrepOutcome::Verified);
    CHECK(controller.progress().stage == PrepStage::Done);

    std::filesystem::remove(image);
}

void test_builtin_uses_legacy_flow() {
    const std::filesystem::path image = make_image("p2-controller-builtin.img");
    FakeSource source(device_info());
    FakeRunner runner;
    PrepController controller(source, runner, {}, [] { return true; });

    CHECK(controller.start_media(media_config(image, booteable::PrepMode::Builtin)));
    CHECK(wait_for([&controller] { return !controller.running(); }));
    CHECK_EQ(runner.runs.load(), 1);
    CHECK_EQ(runner.media_runs.load(), 0);

    std::filesystem::remove(image);
}

void test_validation_failure_does_not_start() {
    const std::filesystem::path image = make_image("p2-controller-invalid.img");
    FakeSource source(device_info());
    FakeRunner runner;
    PrepController controller(source, runner, {}, [] { return true; });

    MediaConfig config = media_config(image);
    config.overwrite_confirmed = false;
    CHECK(!controller.start_media(config));
    CHECK_EQ(runner.media_runs.load(), 0);
    CHECK(controller.result().outcome == PrepOutcome::InvalidTarget);
    CHECK_EQ(controller.result().failed_stage, PrepStage::Validating);

    std::filesystem::remove(image);
}

void test_pause_and_cancel_before_write() {
    const std::filesystem::path image = make_image("p2-controller-pause.img");
    FakeSource source(device_info());
    FakeRunner runner;
    runner.cancel_in_wait = true;
    PrepController controller(source, runner, {}, [] { return true; });

    CHECK(controller.start_media(media_config(image)));
    CHECK(wait_for([&controller] { return controller.waiting_for_continue(); }));
    controller.cancel();
    CHECK(wait_for([&controller] { return !controller.running(); }));
    CHECK(controller.result().outcome == PrepOutcome::Cancelled);
    CHECK(!controller.result().verified);

    std::filesystem::remove(image);
}

void test_cancel_during_write_is_incomplete() {
    const std::filesystem::path image = make_image("p2-controller-partial.img");
    FakeSource source(device_info());
    FakeRunner runner;
    runner.incomplete = true;
    PrepController controller(source, runner, {}, [] { return true; });

    CHECK(controller.start_media(media_config(image)));
    CHECK(wait_for([&controller] { return !controller.running(); }));
    CHECK(controller.result().outcome == PrepOutcome::Incomplete);
    CHECK_EQ(controller.progress().stage, PrepStage::Incomplete);

    std::filesystem::remove(image);
}

void test_inspect_and_candidates() {
    const std::filesystem::path directory =
        temp_path("p2-controller-candidates");
    std::error_code ignored;
    std::filesystem::create_directories(directory, ignored);
    const std::vector<char> chunk(4096, 0x5A);
    for (const char* name : {"a.img", "b.img"}) {
        std::ofstream output(directory / name,
                             std::ios::binary | std::ios::trunc);
        for (int index = 0; index < 256; ++index) {
            output.write(chunk.data(), static_cast<std::streamsize>(chunk.size()));
        }
    }

    FakeSource source(device_info());
    FakeRunner runner;
    PrepController controller(source, runner, {}, [] { return true; });

    std::string error;
    const booteable::ImageInfo info = controller.inspect_image(
        (directory / "a.img").string(), error);
    CHECK(error.empty());
    CHECK_EQ(info.path, (directory / "a.img").string());

    const std::vector<std::string> candidates =
        controller.image_candidates(directory.string());
    CHECK_EQ(candidates.size(), std::size_t{2});
    if (candidates.size() == 2) {
        CHECK(candidates[0].find("a.img") != std::string::npos);
        CHECK(candidates[1].find("b.img") != std::string::npos);
    }

    // Navegador: directorios primero, solo .iso/.img y sin archivos ocultos.
    std::filesystem::create_directories(directory / "sub", ignored);
    std::ofstream(directory / "nota.txt", std::ios::binary).put('x');
    std::ofstream(directory / ".oculto.iso", std::ios::binary).put('x');

    std::string browse_error;
    const std::vector<booteable::DirectoryEntry> entries =
        controller.browse_images(directory.string(), browse_error);
    CHECK(browse_error.empty());
    CHECK_EQ(entries.size(), std::size_t{3});
    if (entries.size() == 3) {
        CHECK(entries[0].is_directory);
        CHECK_EQ(entries[0].name, std::string("sub"));
        CHECK_EQ(entries[1].name, std::string("a.img"));
        CHECK_EQ(entries[2].name, std::string("b.img"));
        CHECK(entries[1].size_bytes > 0);
    }
    CHECK(controller.is_directory(directory.string()));
    CHECK(!controller.is_directory((directory / "a.img").string()));
    CHECK_EQ(controller.parent_directory((directory / "sub").string()),
             directory.string());

    browse_error.clear();
    CHECK(controller.browse_images((directory / "nope").string(),
                                   browse_error)
              .empty());
    CHECK(!browse_error.empty());

    error.clear();
    controller.inspect_image("", error);
    CHECK(!error.empty());

    std::filesystem::remove_all(directory);
}

} // namespace

void run_prep_controller_p2_tests() {
    test_start_media_dispatches_run_media();
    test_builtin_uses_legacy_flow();
    test_validation_failure_does_not_start();
    test_pause_and_cancel_before_write();
    test_cancel_during_write_is_incomplete();
    test_inspect_and_candidates();
}
