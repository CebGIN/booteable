#ifndef BOOTEABLE_IMAGE_IMAGEPROBE_HPP
#define BOOTEABLE_IMAGE_IMAGEPROBE_HPP

#include <string>
#include <vector>

#include "domain/Types.hpp"
#include "image/ImageSource.hpp"

namespace booteable {

class ImageProbe {
public:
    bool probe(const ImageSource& source, ImageInfo& info,
               std::vector<MediaFile>& files, std::string& error) const;
};

} // namespace booteable

#endif // BOOTEABLE_IMAGE_IMAGEPROBE_HPP
