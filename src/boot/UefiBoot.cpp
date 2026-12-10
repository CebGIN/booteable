#include "boot/UefiBoot.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <string>
#include <vector>

#include "boot/BootProvisioner.hpp"

namespace booteable {
namespace {

constexpr const char* kCanonicalEfi = "EFI/BOOT/BOOTX64.EFI";

std::string lower_ascii(const std::string& text) {
    std::string result = text;
    std::transform(result.begin(), result.end(), result.begin(),
                   [](unsigned char character) {
                       return static_cast<char>(std::tolower(character));
                   });
    return result;
}

bool starts_with(const std::string& text, const std::string& prefix) {
    return text.size() >= prefix.size() &&
           text.compare(0, prefix.size(), prefix) == 0;
}

const BootInput* find_input(const std::vector<BootInput>& inputs,
                            const std::string& path) {
    const std::string wanted = lower_ascii(path);
    for (const BootInput& input : inputs) {
        if (lower_ascii(input.path) == wanted) {
            return &input;
        }
    }
    return nullptr;
}

bool is_uefi_tree(const std::string& path) {
    const std::string lower = lower_ascii(path);
    return starts_with(lower, "efi/") || starts_with(lower, "grub/") ||
           starts_with(lower, "boot/grub/");
}

bool loader_is_pe(const BootInput& input, std::string& error) {
    if (input.source_path.empty()) {
        error = "El cargador UEFI no tiene un archivo de origen.";
        return false;
    }
    std::ifstream stream(input.source_path, std::ios::binary);
    if (!stream) {
        error = "No se pudo abrir el cargador UEFI '" +
                input.source_path.string() + "'.";
        return false;
    }
    stream.seekg(static_cast<std::streamoff>(input.source_offset),
                 std::ios::beg);
    char magic[2] = {0, 0};
    stream.read(magic, 2);
    if (stream.gcount() != 2 || magic[0] != 'M' || magic[1] != 'Z') {
        error = "El cargador UEFI no es un ejecutable PE válido.";
        return false;
    }
    return true;
}

void add_file(BootPlan& plan, const BootInput& input, const std::string& path) {
    const std::string lower = lower_ascii(path);
    for (const BootFile& file : plan.files) {
        if (lower_ascii(file.path) == lower) {
            return;
        }
    }
    BootFile file;
    file.path = path;
    file.source_path = input.source_path;
    file.source_offset = input.source_offset;
    file.size_bytes = input.size_bytes;
    plan.files.push_back(std::move(file));
}

} // namespace

BootPlan plan_uefi_boot(const BootRequest& request) {
    BootPlan plan;
    if (request.config.target != FirmwareTarget::Uefi) {
        plan.error = "El destino elegido no es UEFI.";
        return plan;
    }

    const BootInput* loader = nullptr;
    if (!request.efi_loader_path.empty()) {
        loader = find_input(request.available, request.efi_loader_path);
        if (loader == nullptr) {
            plan.error = "No se encontró el cargador UEFI indicado en la ISO.";
            return plan;
        }
    } else {
        loader = find_input(request.available, kCanonicalEfi);
        if (loader == nullptr) {
            plan.error =
                "La ISO no incluye `EFI/BOOT/BOOTX64.EFI` visible en el "
                "árbol.";
            return plan;
        }
    }
    if (!loader_is_pe(*loader, plan.error)) {
        return plan;
    }

    for (const BootInput& input : request.available) {
        if (&input == loader || !is_uefi_tree(input.path)) {
            continue;
        }
        add_file(plan, input, input.path);
    }
    add_file(plan, *loader, kCanonicalEfi);

    if (plan.files.empty()) {
        plan.error = "El plan UEFI quedó vacío.";
        return plan;
    }
    plan.ok = true;
    plan.uefi = true;
    return plan;
}

} // namespace booteable
