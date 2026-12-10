#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "TestHarness.hpp"
#include "device/FaultyDeviceWriter.hpp"
#include "device/FileDeviceWriter.hpp"
#include "device/MountManager.hpp"
#include "device/RawImageFlasher.hpp"

namespace {

using booteable::DeviceInfo;
using booteable::FileDeviceWriter;
using booteable::MountManager;
using booteable::PrepOutcome;
using booteable::PrepProgress;
using booteable::PrepResult;
using booteable::PrepStage;
using booteable::RawFlashCallbacks;
using booteable::RawFlashOptions;

std::filesystem::path temp_path(const std::string& name) {
    const std::filesystem::path path =
        std::filesystem::temp_directory_path() / name;
    std::error_code ignored;
    std::filesystem::remove(path, ignored);
    return path;
}

DeviceInfo file_device(const std::filesystem::path& path,
                       std::uint64_t size_bytes) {
    DeviceInfo device;
    device.path = path.string();
    device.by_id = path.string();
    device.serial = "raw-flasher-test";
    device.size_bytes = size_bytes;
    device.logical_sector = 512;
    device.removable = true;
    device.transport = booteable::DeviceTransport::Virtual;
    return device;
}

std::filesystem::path empty_mountinfo(const std::string& name) {
    const std::filesystem::path path = temp_path(name);
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    return path;
}

std::filesystem::path make_image(const std::string& name,
                                 std::uint64_t bytes) {
    const std::filesystem::path path = temp_path(name);
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    std::vector<char> chunk(4096);
    std::uint64_t written = 0;
    while (written < bytes) {
        for (std::size_t index = 0; index < chunk.size(); ++index) {
            chunk[index] = static_cast<char>((written + index) % 251);
        }
        const std::size_t take =
            static_cast<std::size_t>(std::min<std::uint64_t>(chunk.size(),
                                                            bytes - written));
        output.write(chunk.data(), static_cast<std::streamsize>(take));
        written += take;
    }
    return path;
}

bool same_content(const std::filesystem::path& first,
                  const std::filesystem::path& second, std::uint64_t bytes) {
    std::ifstream left(first, std::ios::binary);
    std::ifstream right(second, std::ios::binary);
    std::vector<char> a(8192);
    std::vector<char> b(8192);
    std::uint64_t done = 0;
    while (done < bytes) {
        const std::size_t take =
            static_cast<std::size_t>(std::min<std::uint64_t>(a.size(),
                                                            bytes - done));
        left.read(a.data(), static_cast<std::streamsize>(take));
        right.read(b.data(), static_cast<std::streamsize>(take));
        if (left.gcount() != static_cast<std::streamsize>(take) ||
            right.gcount() != static_cast<std::streamsize>(take)) {
            return false;
        }
        for (std::size_t index = 0; index < take; ++index) {
            if (a[index] != b[index]) {
                return false;
            }
        }
        done += take;
    }
    return true;
}

// Simula un single-bit flip en el primer bloque escrito para forzar una
// discrepancia de SHA-256 en la relectura.
class CorruptingWriter final : public FileDeviceWriter {
public:
    using FileDeviceWriter::FileDeviceWriter;

    bool write(const std::byte* data, std::size_t bytes,
               std::string& error) override {
        std::vector<std::byte> copy(data, data + bytes);
        if (!corrupted_ && !copy.empty()) {
            copy[0] = static_cast<std::byte>(
                std::to_integer<unsigned>(copy[0]) ^ 1u);
            corrupted_ = true;
        }
        return FileDeviceWriter::write(copy.data(), copy.size(), error);
    }

private:
    bool corrupted_ = false;
};

void test_roundtrip() {
    const std::uint64_t bytes = 3ull * booteable::kMib;
    const std::filesystem::path image = make_image("raw-test-source.img", bytes);
    const std::filesystem::path dest = temp_path("raw-test-target.img");
    const std::filesystem::path mountinfo =
        empty_mountinfo("raw-test-mountinfo");

    FileDeviceWriter writer(true, true);
    MountManager mounts(mountinfo);
    const PrepResult result = booteable::flash_raw_image(
        file_device(dest, bytes), image, writer, mounts);

    CHECK(result.outcome == PrepOutcome::Verified);
    CHECK(result.verified);
    CHECK(result.synchronized);
    CHECK(result.failed_stage == PrepStage::Idle);
    CHECK_EQ(result.bytes_written, bytes);
    CHECK_EQ(result.image_sha256, result.device_sha256);
    CHECK_EQ(std::filesystem::file_size(dest), bytes);
    CHECK(same_content(image, dest, bytes));

    std::filesystem::remove(image);
    std::filesystem::remove(dest);
    std::filesystem::remove(mountinfo);
}

void test_clear_tail() {
    const std::uint64_t image_bytes = 2ull * booteable::kMib;
    const std::uint64_t device_bytes = 4ull * booteable::kMib;
    const std::filesystem::path image =
        make_image("raw-test-tail-source.img", image_bytes);
    const std::filesystem::path dest = temp_path("raw-test-tail-target.img");
    const std::filesystem::path mountinfo =
        empty_mountinfo("raw-test-tail-mountinfo");

    RawFlashOptions options;
    options.clear_tail = true;
    FileDeviceWriter writer(true, true);
    MountManager mounts(mountinfo);
    const PrepResult result = booteable::flash_raw_image(
        file_device(dest, device_bytes), image, writer, mounts, options);

    CHECK(result.outcome == PrepOutcome::Verified);
    CHECK_EQ(result.bytes_written, device_bytes);

    bool zero = true;
    {
        std::ifstream output(dest, std::ios::binary);
        output.seekg(static_cast<std::streamoff>(image_bytes));
        std::vector<char> tail(4096, 1);
        output.read(tail.data(), static_cast<std::streamsize>(tail.size()));
        for (char value : tail) {
            if (value != 0) {
                zero = false;
            }
        }
    }
    CHECK(zero);

    std::filesystem::remove(image);
    std::filesystem::remove(dest);
    std::filesystem::remove(mountinfo);
}

void test_corruption_is_detected() {
    const std::uint64_t bytes = 2ull * booteable::kMib;
    const std::filesystem::path image =
        make_image("raw-test-bad-source.img", bytes);
    const std::filesystem::path dest = temp_path("raw-test-bad-target.img");
    const std::filesystem::path mountinfo =
        empty_mountinfo("raw-test-bad-mountinfo");

    CorruptingWriter writer(true, true);
    MountManager mounts(mountinfo);
    const PrepResult result = booteable::flash_raw_image(
        file_device(dest, bytes), image, writer, mounts);

    CHECK(result.outcome == PrepOutcome::VerificationFailed);
    CHECK(!result.verified);
    CHECK(result.failed_stage == PrepStage::Verifying);
    CHECK(result.image_sha256 != result.device_sha256);

    std::filesystem::remove(image);
    std::filesystem::remove(dest);
    std::filesystem::remove(mountinfo);
}

void test_cancel_mid_write() {
    const std::uint64_t bytes = 8ull * booteable::kMib;
    const std::filesystem::path image =
        make_image("raw-test-cancel-source.img", bytes);
    const std::filesystem::path dest = temp_path("raw-test-cancel-target.img");
    const std::filesystem::path mountinfo =
        empty_mountinfo("raw-test-cancel-mountinfo");

    std::atomic_bool cancel{false};
    RawFlashCallbacks callbacks;
    callbacks.cancel = &cancel;
    callbacks.progress = [&cancel](const PrepProgress& progress) {
        if (progress.stage == PrepStage::Writing && progress.bytes_done > 0) {
            cancel.store(true);
        }
    };

    FileDeviceWriter writer(true, true);
    MountManager mounts(mountinfo);
    const PrepResult result = booteable::flash_raw_image(
        file_device(dest, bytes), image, writer, mounts, RawFlashOptions{},
        callbacks);

    CHECK(result.outcome == PrepOutcome::Incomplete);
    CHECK(result.failed_stage == PrepStage::Writing);
    CHECK(!result.verified);
    CHECK(result.bytes_written > 0);
    CHECK(result.bytes_written < bytes);

    std::filesystem::remove(image);
    std::filesystem::remove(dest);
    std::filesystem::remove(mountinfo);
}

void test_oversized_image_does_not_open_device() {
    const std::uint64_t bytes = 2ull * booteable::kMib;
    const std::filesystem::path image =
        make_image("raw-test-big-source.img", bytes);
    const std::filesystem::path dest = temp_path("raw-test-big-target.img");
    const std::filesystem::path mountinfo =
        empty_mountinfo("raw-test-big-mountinfo");

    FileDeviceWriter writer(true, true);
    MountManager mounts(mountinfo);
    const PrepResult result = booteable::flash_raw_image(
        file_device(dest, bytes - 1), image, writer, mounts);

    CHECK(result.outcome == PrepOutcome::InsufficientSpace);
    CHECK(result.failed_stage == PrepStage::Validating);
    CHECK(!result.synchronized);
    CHECK(!std::filesystem::exists(dest));

    std::filesystem::remove(image);
    std::filesystem::remove(mountinfo);
}

void test_exact_size_is_enforced() {
    const std::uint64_t bytes = 2ull * booteable::kMib;
    const std::filesystem::path image =
        make_image("raw-test-exact-source.img", bytes);
    const std::filesystem::path dest = temp_path("raw-test-exact-target.img");
    const std::filesystem::path mountinfo =
        empty_mountinfo("raw-test-exact-mountinfo");

    RawFlashOptions options;
    options.require_exact_size = true;
    FileDeviceWriter writer(true, true);
    MountManager mounts(mountinfo);
    const PrepResult result = booteable::flash_raw_image(
        file_device(dest, bytes + booteable::kMib), image, writer, mounts,
        options);

    CHECK(result.outcome == PrepOutcome::InvalidTarget);
    CHECK(result.failed_stage == PrepStage::Validating);
    CHECK(!std::filesystem::exists(dest));

    std::filesystem::remove(image);
    std::filesystem::remove(mountinfo);
}

void test_device_error_mid_write() {
    const std::uint64_t bytes = 4ull * booteable::kMib;
    const std::filesystem::path image =
        make_image("raw-test-enodev-source.img", bytes);
    const std::filesystem::path dest = temp_path("raw-test-enodev-target.img");
    const std::filesystem::path mountinfo =
        empty_mountinfo("raw-test-enodev-mountinfo");

    FileDeviceWriter inner(true, true);
    booteable::FaultyDeviceWriter writer(inner);
    writer.fail_after(booteable::kMib, ENODEV);
    MountManager mounts(mountinfo);
    const PrepResult result = booteable::flash_raw_image(
        file_device(dest, bytes), image, writer, mounts);

    CHECK(result.outcome == PrepOutcome::Disconnected);
    CHECK(result.failed_stage == PrepStage::Writing);
    CHECK(!result.verified);
    CHECK(result.bytes_written > 0);

    std::filesystem::remove(image);
    std::filesystem::remove(dest);
    std::filesystem::remove(mountinfo);
}

} // namespace

void run_raw_flasher_tests() {
    test_roundtrip();
    test_clear_tail();
    test_corruption_is_detected();
    test_cancel_mid_write();
    test_oversized_image_does_not_open_device();
    test_exact_size_is_enforced();
    test_device_error_mid_write();
}
