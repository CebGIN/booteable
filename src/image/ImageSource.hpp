#ifndef BOOTEABLE_IMAGE_IMAGESOURCE_HPP
#define BOOTEABLE_IMAGE_IMAGESOURCE_HPP

#include <cstddef>
#include <cstdint>
#include <string>

namespace booteable {

class ImageSource {
public:
    virtual ~ImageSource() = default;

    virtual std::uint64_t size() const = 0;
    virtual bool read_at(std::uint64_t offset, void* data, std::size_t length,
                         std::string& error) const = 0;
};

} // namespace booteable

#endif // BOOTEABLE_IMAGE_IMAGESOURCE_HPP
