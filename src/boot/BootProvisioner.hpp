#ifndef BOOTEABLE_BOOT_BOOTPROVISIONER_HPP
#define BOOTEABLE_BOOT_BOOTPROVISIONER_HPP

#include "boot/BootPlan.hpp"

namespace booteable {

// Elige el provisionador según `config.target`. Devuelve un plan con `ok` en
// false y un motivo en español si la combinación no se admite o la ISO no
// incluye el cargador. No abre ni escribe el dispositivo.
BootPlan plan_boot(const BootRequest& request);

} // namespace booteable

#endif // BOOTEABLE_BOOT_BOOTPROVISIONER_HPP
