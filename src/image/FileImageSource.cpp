#include "image/FileImageSource.hpp"

namespace booteable {

bool FileImageSource::open(const std::filesystem::path& path,
                           std::string& error) {
    return file_.open_read(path, error);
}

} // namespace booteable
