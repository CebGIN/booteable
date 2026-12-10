#ifndef BOOTEABLE_BOOT_SYSLINUXBOOT_HPP
#define BOOTEABLE_BOOT_SYSLINUXBOOT_HPP

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "boot/BootPlan.hpp"

namespace booteable {

struct BootRequest;

// Posición del código de ldlinux.bss dentro de un sector de arranque FAT.
constexpr std::size_t kSyslinuxVbrCodeOffset = 0x5A;
constexpr std::size_t kSyslinuxMbrCodeBytes = 440;

// Planifica el arranque BIOS con SYSLINUX: exige MBR, copia la configuración
// visible de la ISO, sus módulos y el núcleo embebido. No escribe nada.
BootPlan plan_syslinux_boot(const BootRequest& request);

// Rellena la plantilla de ldlinux.sys con el mapa de sectores real. El archivo
// debe ser contiguo y empezar en `first_sector` (sector relativo al volumen).
bool patch_syslinux_ldlinux(const std::vector<std::uint8_t>& base,
                            std::uint64_t first_sector,
                            std::vector<std::uint8_t>& out, std::string& error);

// Combina el BPB que escribió FatBuilder con el código de ldlinux.bss y el
// puntero al primer sector de ldlinux.sys.
bool patch_syslinux_vbr(const std::vector<std::uint8_t>& bpb_sector,
                        const std::vector<std::uint8_t>& vbr_code,
                        const std::vector<std::uint8_t>& ldlinux_base,
                        std::uint64_t first_sector,
                        std::vector<std::uint8_t>& out, std::string& error);

// Relee el medio y comprueba el MBR (código y partición activa) y el boot
// sector del volumen (firma SYSLINUX y puntero a ldlinux.sys).
bool verify_syslinux_install(const std::filesystem::path& image,
                             std::uint64_t partition_lba,
                             const std::vector<std::uint8_t>& mbr_code,
                             const std::vector<std::uint8_t>& vbr_code,
                             const std::vector<std::uint8_t>& ldlinux_base,
                             std::uint64_t first_sector, std::string& error);

} // namespace booteable

#endif // BOOTEABLE_BOOT_SYSLINUXBOOT_HPP
