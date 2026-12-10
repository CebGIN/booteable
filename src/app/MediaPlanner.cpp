#include "app/MediaPlanner.hpp"

#include <utility>

#include "boot/BootProvisioner.hpp"
#include "domain/Validation.hpp"

namespace booteable {
namespace {

BootPlan boot_plan_for(const MediaPlan& plan) {
    BootRequest request;
    request.config = plan.config;
    request.efi_loader_path = plan.image.efi_loader_path;
    request.bios_config_path = plan.image.bios_loader_path;
    for (const MediaFile& file : plan.files) {
        request.available.push_back(BootInput{file.path,
                                              plan.config.image_path,
                                              file.source_offset,
                                              file.size_bytes});
    }
    return plan_boot(request);
}

BootSupport boot_support_for(const BootPlan& boot) {
    BootSupport support = BootSupport::None;
    if (boot.uefi) {
        support = support | BootSupport::Uefi;
    }
    if (boot.syslinux) {
        support = support | BootSupport::Bios;
    }
    return support;
}

} // namespace

MediaPlanResult make_media_plan(const MediaConfig& config,
                                const ImageInfo& image,
                                const std::vector<MediaFile>& files) {
    MediaPlanResult result;
    result.plan.config = config;
    result.plan.image = image;
    result.plan.files = files;
    result.plan.warnings = image.warnings;

    const ValidationReport validation = validate_media_config(config, image, files);
    if (!validation.ok()) {
        result.error = validation.issues.front().message;
        return result;
    }

    const CapacityEstimate capacity = estimate(config, image, files);
    if (!capacity.ok) {
        result.error = capacity.error.empty()
                           ? "No hay espacio suficiente en el destino."
                           : capacity.error;
        return result;
    }
    result.plan.capacity = capacity;

    // El provisionador solo intervene en la extracción: raw copia la imagen
    // tal cual y el modo integrado ya trae su propio BOOTX64.EFI.
    if (config.mode == PrepMode::IsoExtract) {
        const BootPlan boot = boot_plan_for(result.plan);
        if (!boot.ok) {
            result.error = boot.error;
            return result;
        }
        result.plan.boot = boot_support_for(boot);
    }
    result.ok = true;
    return result;
}

bool make_media_build_request(const MediaPlan& plan,
                              const std::filesystem::path& output,
                              MediaBuildRequest& request, std::string& error) {
    const BootPlan boot = boot_plan_for(plan);
    if (!boot.ok) {
        error = boot.error;
        return false;
    }

    request = MediaBuildRequest{};
    request.output = output;
    request.config = plan.config;
    request.boot = boot;
    request.files.reserve(plan.files.size());
    for (const MediaFile& file : plan.files) {
        MediaSourceFile source;
        source.path = file.path;
        source.source_path = plan.config.image_path;
        source.source_offset = file.source_offset;
        source.size_bytes = file.size_bytes;
        request.files.push_back(std::move(source));
    }
    return true;
}

} // namespace booteable
