#include "boot/BootProvisioner.hpp"

#include "boot/SyslinuxBoot.hpp"
#include "boot/UefiBoot.hpp"

namespace booteable {

BootPlan plan_boot(const BootRequest& request) {
    switch (request.config.target) {
    case FirmwareTarget::Uefi:
        return plan_uefi_boot(request);
    case FirmwareTarget::Bios:
        return plan_syslinux_boot(request);
    case FirmwareTarget::Hybrid:
        break;
    }

    BootPlan plan;
    plan.error =
        "Al extraer una ISO elegí un solo firmware: BIOS o UEFI, no ambos.";
    return plan;
}

} // namespace booteable
