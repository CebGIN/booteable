#ifndef BOOTEABLE_IMAGE_FILEIMAGESOURCE_HPP
#define BOOTEABLE_IMAGE_FILEIMAGESOURCE_HPP

#include <filesystem>
#include <string>

#include "image/ImageFile.hpp"
#include "image/ImageSource.hpp"

namespace booteable {

class FileImageSource final : public ImageSource {
public:
    bool open(const std::filesystem::path& path, std::string& error);
    std::uint64_t size() const override { return file_.size(); }
    bool read_at(std::uint64_t offset, void* data, std::size_t length,
                 std::string& error) const override {
        return file_.read_at(offset, data, length, error);
    }

private:
    ImageFile file_;
};

} // namespace booteable

#endif // BOOTEABLE_IMAGE_FILEIMAGESOURCE_HPP
