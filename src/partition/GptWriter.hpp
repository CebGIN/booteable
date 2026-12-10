#ifndef BOOTEABLE_PARTITION_GPTWRITER_HPP
#define BOOTEABLE_PARTITION_GPTWRITER_HPP

#include <cstdint>
#include <string>
#include <vector>

#include "image/GptWriter.hpp"
#include "partition/PartitionLayout.hpp"

namespace booteable {

/*
    GPT de una sola ESP. Reutiliza el formato y los CRC32 de WP2, pero toma la
    geometría de `PartitionLayout` para que el constructor del medio no dependa
    de la ESP fija de la parte 1. Las funciones devuelven la región completa
    (cabecera + entradas) lista para escribir con `ImageFile::write_at`.
*/
class GptWriter {
public:
    static std::vector<std::uint8_t> protective_mbr(
        const PartitionLayout& layout);

    static std::vector<std::uint8_t> primary(
        const PartitionLayout& layout, const std::string& volume_label);

    static std::vector<std::uint8_t> backup(
        const PartitionLayout& layout, const std::string& volume_label);

    static GptGuids guids();

private:
    static ImageLayout image_layout(const PartitionLayout& layout);
};

} // namespace booteable

#endif // BOOTEABLE_PARTITION_GPTWRITER_HPP
