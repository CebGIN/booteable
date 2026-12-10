#ifndef BOOTEABLE_BOOT_UEFIBOOT_HPP
#define BOOTEABLE_BOOT_UEFIBOOT_HPP

#include "boot/BootPlan.hpp"

namespace booteable {

struct BootRequest;

// Planifica el arranque UEFI copiando el cargador visible en la ISO al camino
// canónico `EFI/BOOT/BOOTX64.EFI` y el resto del árbol `EFI/`. No escribe
// nada; el constructor del medio aplica el plan.
BootPlan plan_uefi_boot(const BootRequest& request);

} // namespace booteable

#endif // BOOTEABLE_BOOT_UEFIBOOT_HPP
