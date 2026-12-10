#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

#include "EmbeddedBootImage.hpp"
#include "app/MediaPlanner.hpp"
#include "app/PrepRunner.hpp"
#include "boot/BootProvisioner.hpp"
#include "device/DeviceFlasher.hpp"
#include "device/MountManager.hpp"
#include "device/PosixDeviceWriter.hpp"
#include "device/SafetyPolicy.hpp"
#include "device/SysfsBlockDeviceSource.hpp"
#include "domain/Types.hpp"
#include "image/BootImageBuilder.hpp"
#include "image/FileImageSource.hpp"
#include "image/ImageProbe.hpp"
#include "image/ImageVerifier.hpp"
#include "image/MediaImageBuilder.hpp"

#ifndef BOOTEABLE_VERSION
#define BOOTEABLE_VERSION "0.3.0-wp3"
#endif

namespace {

using booteable::BootImageSpec;
using booteable::ImageBuildResult;
using booteable::ImageManifest;
using booteable::kMib;

void print_usage() {
    std::cout <<
        "booteable-image " BOOTEABLE_VERSION "\n"
        "\n"
        "Uso:\n"
        "  booteable-image build  --output RUTA [--size-mb N] [--esp-mib N]\n"
        "                         [--label ETIQUETA] [--sector-size 512|4096]\n"
        "  booteable-image inspect --image RUTA\n"
        "  booteable-image verify  --image RUTA\n"
        "  booteable-image media   --iso RUTA --output RUTA --size-mb N\n"
        "                         [--scheme gpt|mbr] [--target uefi|bios]\n"
        "                         [--fs fat32|fat16] [--label ETIQUETA]\n"
        "  booteable-image flash   --device RUTA --image RUTA [--yes]\n"
        "  booteable-image prepare --device RUTA --image RUTA\n"
        "                         [--mode builtin|raw|iso] [--scheme gpt|mbr]\n"
        "                         [--boot uefi|bios] [--fs fat32|fat16]\n"
        "                         [--label ETIQUETA] [--cluster N]\n"
        "                         [--quick|--full] [--size-mb N] --yes\n"
        "  booteable-image --help | --version\n"
        "\n"
        "build:  construye MBR + GPT + ESP FAT32 con el BOOTX64.EFI incrustado y\n"
        "        relee la imagen para verificar. El archivo es disperso y tiene\n"
        "        exactamente el tamaño pedido.\n"
        "inspect: identifica ISO/GPT/MBR, El Torito, cargadores y advertencias sin\n"
        "         modificar la imagen.\n"
        "media:  extrae una ISO a una sola partición FAT con el cargador UEFI\n"
        "        copiado o SYSLINUX instalado. Sin cargador visible se rechaza\n"
        "        antes de crear el archivo de salida.\n"
        "verify:  relee estructura, CRC, FAT, árbol EFI/BOOT y SHA-256 del binario.\n"
        "flash:   valida el destino, desmonta, escribe, sincroniza y relee. Sin\n"
        "        --yes pide confirmación explícita. Un archivo regular se acepta\n"
        "        como destino de prueba, nunca un disco del sistema.\n"
        "prepare: unifica los modos Builtin/Raw/IsoExtract sobre el archivo de\n"
        "        destino. Inspecciona, valida y planifica antes de escribir; con\n"
        "        --yes no pide confirmación. Sin --yes no se crea la salida.\n";
}

bool parse_u64(const std::string& text, std::uint64_t& out) {
    if (text.empty()) {
        return false;
    }
    std::uint64_t value = 0;
    for (char character : text) {
        if (character < '0' || character > '9') {
            return false;
        }
        const std::uint64_t digit = static_cast<std::uint64_t>(character - '0');
        if (value > (UINT64_MAX - digit) / 10) {
            return false;
        }
        value = value * 10 + digit;
    }
    out = value;
    return true;
}

void print_manifest(const ImageManifest& manifest) {
    static const char* const kNames[] = {
        "MBR", "GPT primaria", "ESP FAT32", "GPT de respaldo"};
    std::cout << "  Regiones verificadas:\n";
    for (std::size_t index = 0; index < manifest.regions.size(); ++index) {
        const booteable::ImageRegion& region = manifest.regions[index];
        std::cout << "    " << (index < 4 ? kNames[index] : "región")
                  << " · offset " << region.offset << " · " << region.length
                  << " bytes · sha256 " << region.sha256.substr(0, 16) << "…\n";
    }
    std::cout << "  Manifiesto sha256: " << manifest.manifest_sha256 << "\n";
}

int command_build(const std::vector<std::string>& args) {
    std::string output;
    std::string label = "BOOTEABLE";
    std::uint64_t size_mb = 0;
    std::uint64_t esp_mib = 0;
    bool has_size = false;
    bool has_esp = false;
    std::uint32_t sector_size = 512;

    for (std::size_t index = 0; index < args.size(); ++index) {
        const std::string& option = args[index];
        const auto value = [&args, &index, &option]() -> std::string {
            if (index + 1 >= args.size()) {
                std::cerr << "Falta el valor de " << option << ".\n";
                return {};
            }
            return args[++index];
        };

        if (option == "--output") {
            output = value();
        } else if (option == "--size-mb") {
            const std::string text = value();
            if (!parse_u64(text, size_mb) || size_mb == 0) {
                std::cerr << "--size-mb requiere un entero positivo.\n";
                return 2;
            }
            has_size = true;
        } else if (option == "--esp-mib") {
            const std::string text = value();
            if (!parse_u64(text, esp_mib) || esp_mib == 0) {
                std::cerr << "--esp-mib requiere un entero positivo.\n";
                return 2;
            }
            has_esp = true;
        } else if (option == "--label") {
            label = value();
        } else if (option == "--sector-size") {
            std::uint64_t parsed = 0;
            if (!parse_u64(value(), parsed) ||
                (parsed != 512 && parsed != 4096)) {
                std::cerr << "--sector-size debe ser 512 o 4096.\n";
                return 2;
            }
            sector_size = static_cast<std::uint32_t>(parsed);
        } else {
            std::cerr << "Opción desconocida: " << option << "\n";
            return 2;
        }
    }

    if (output.empty()) {
        std::cerr << "build requiere --output RUTA.\n";
        return 2;
    }
    if (!has_size) {
        // 4Kn necesita una ESP mínima de 260 MiB; el valor por defecto deja
        // lugar para la GPT y una ESP cómoda. En 512 se parte de 64 MiB y, si
        // no entra, compute_layout ajusta la ESP automática.
        size_mb = sector_size == 4096 ? 512 : 64;
    }
    if (size_mb > UINT64_MAX / kMib) {
        std::cerr << "--size-mb es demasiado grande.\n";
        return 2;
    }
    if (has_esp && esp_mib > UINT64_MAX / kMib) {
        std::cerr << "--esp-mib es demasiado grande.\n";
        return 2;
    }

    BootImageSpec spec;
    spec.disk_bytes = size_mb * kMib;
    spec.esp_bytes = has_esp ? esp_mib * kMib : 0;
    spec.volume_label = label;
    spec.logical_sector = sector_size;

    const ImageBuildResult result = booteable::build_boot_image(
        output, spec, booteable::kBootEfi, booteable::kBootEfiSize);
    if (!result.ok) {
        std::cerr << "No se pudo construir la imagen: " << result.error << "\n";
        return 1;
    }

    std::cout << "Imagen construida y verificada: " << output << "\n"
              << "  Archivo: " << result.manifest.disk_bytes << " bytes ("
              << result.manifest.disk_bytes / kMib << " MiB)\n"
              << "  Sector lógico: " << result.layout.sector_size << " bytes\n"
              << "  GPT primaria en LBA 1 · entrada_sectores "
              << result.layout.entry_sectors << "\n"
              << "  ESP en LBA " << result.layout.esp_first_lba << " · "
              << result.esp_bytes / kMib << " MiB · FAT "
              << result.layout.fat_sectors << " sectores · "
              << result.layout.cluster_count << " clústeres\n"
              << "  GPT de respaldo en LBA " << result.layout.backup_header_lba
              << "\n"
              << "  EFI: " << booteable::kBootEfiSize << " bytes · sha256 "
              << booteable::kBootEfiSha256 << "\n";
    print_manifest(result.manifest);
    return 0;
}

int command_verify(const std::vector<std::string>& args) {
    std::string image;
    for (std::size_t index = 0; index < args.size(); ++index) {
        if (args[index] == "--image" && index + 1 < args.size()) {
            image = args[++index];
        } else {
            std::cerr << "Opción desconocida o sin valor: " << args[index]
                      << "\n";
            return 2;
        }
    }
    if (image.empty()) {
        std::cerr << "verify requiere --image RUTA.\n";
        return 2;
    }

    ImageManifest manifest;
    std::string error;
    const booteable::ImageVerifier verifier;
    if (!verifier.verify(image, manifest, error)) {
        std::cerr << "La imagen NO verifica: " << error << "\n";
        return 1;
    }

    std::cout << "Imagen verificada: " << image << "\n"
              << "  Tamaño: " << manifest.disk_bytes << " bytes\n";
    print_manifest(manifest);
    return 0;
}

const char* kind_name(booteable::ImageKind kind) {
    using booteable::ImageKind;
    switch (kind) {
    case ImageKind::Iso9660:
        return "ISO9660";
    case ImageKind::IsoHybrid:
        return "ISO híbrida";
    case ImageKind::Udf:
        return "UDF (solo detectada)";
    case ImageKind::RawGpt:
        return "imagen raw con GPT";
    case ImageKind::RawMbr:
        return "imagen raw con MBR";
    case ImageKind::Unknown:
        return "formato desconocido";
    }
    return "formato desconocido";
}

const char* boot_name(booteable::BootSupport boot) {
    using booteable::BootSupport;
    const bool bios = booteable::has_boot(boot, BootSupport::Bios);
    const bool uefi = booteable::has_boot(boot, BootSupport::Uefi);
    if (bios && uefi) {
        return "BIOS y UEFI";
    }
    if (bios) {
        return "BIOS";
    }
    if (uefi) {
        return "UEFI";
    }
    return "ninguno";
}

const char* yes_no(bool value) { return value ? "sí" : "no"; }

std::string path_or_none(const std::string& path) {
    return path.empty() ? "(no encontrado)" : path;
}

int command_inspect(const std::vector<std::string>& args) {
    std::string image;
    for (std::size_t index = 0; index < args.size(); ++index) {
        if (args[index] == "--image" && index + 1 < args.size()) {
            image = args[++index];
        } else {
            std::cerr << "Opción desconocida o sin valor: " << args[index]
                      << "\n";
            return 2;
        }
    }
    if (image.empty()) {
        std::cerr << "inspect requiere --image RUTA.\n";
        return 2;
    }

    booteable::FileImageSource source;
    std::string error;
    if (!source.open(image, error)) {
        std::cerr << "No se pudo abrir la imagen: " << error << "\n";
        return 1;
    }

    booteable::ImageProbe inspector;
    booteable::ImageInfo info;
    std::vector<booteable::MediaFile> files;
    if (!inspector.probe(source, info, files, error)) {
        std::cerr << "No se pudo inspeccionar la imagen: " << error << "\n";
        return 1;
    }
    info.path = image;

    std::uint64_t largest = 0;
    for (const booteable::MediaFile& file : files) {
        largest = std::max(largest, file.size_bytes);
    }

    std::cout << "Imagen inspeccionada: " << info.path << "\n"
              << "  Tamaño: " << info.size_bytes << " bytes\n"
              << "  Tipo: " << kind_name(info.kind) << "\n"
              << "  Sector lógico: " << info.sector_size << " bytes\n"
              << "  Esquema detectado: "
              << (info.detected_scheme == booteable::PartitionScheme::Gpt
                      ? "GPT"
                      : "MBR")
              << "\n"
              << "  Arranque: " << boot_name(info.boot) << "\n"
              << "  Cargador UEFI: " << path_or_none(info.efi_loader_path)
              << "\n"
              << "  Cargador BIOS: " << path_or_none(info.bios_loader_path)
              << "\n"
              << "  Etiqueta: "
              << (info.volume_label.empty() ? "(sin etiqueta)"
                                            : info.volume_label)
              << "\n"
              << "  ISO9660: " << yes_no(info.has_iso9660)
              << " · Joliet: " << yes_no(info.has_joliet)
              << " · Rock Ridge: " << yes_no(info.has_rock_ridge)
              << " · UDF: " << yes_no(info.has_udf) << "\n"
              << "  Híbrida: " << yes_no(info.hybrid)
              << " · requiere tamaño exacto: "
              << yes_no(info.requires_exact_size) << "\n"
              << "  Archivos: " << files.size() << " · mayor archivo: "
              << largest << " bytes\n"
              << "  Límite por archivo FAT: " << booteable::kFatMaxFileBytes
              << " bytes\n";
    if (!info.warnings.empty()) {
        std::cout << "  Advertencias:\n";
        for (const std::string& warning : info.warnings) {
            std::cout << "    - " << warning << "\n";
        }
    }
    return 0;
}

int command_media(const std::vector<std::string>& args) {
    std::string iso;
    std::string output;
    std::string scheme_text = "gpt";
    std::string target_text = "uefi";
    std::string fs_text = "fat32";
    std::string label = "BOOTEABLE";
    std::uint64_t size_mb = 0;

    for (std::size_t index = 0; index < args.size(); ++index) {
        const std::string& option = args[index];
        const bool has_value = index + 1 < args.size();
        if (option == "--iso" && has_value) {
            iso = args[++index];
        } else if (option == "--output" && has_value) {
            output = args[++index];
        } else if (option == "--scheme" && has_value) {
            scheme_text = args[++index];
        } else if (option == "--target" && has_value) {
            target_text = args[++index];
        } else if (option == "--fs" && has_value) {
            fs_text = args[++index];
        } else if (option == "--label" && has_value) {
            label = args[++index];
        } else if (option == "--size-mb" && has_value) {
            size_mb = std::strtoull(args[++index].c_str(), nullptr, 10);
        } else {
            std::cerr << "Opción desconocida o sin valor: " << option << "\n";
            return 2;
        }
    }

    if (iso.empty() || output.empty() || size_mb == 0) {
        std::cerr << "media requiere --iso RUTA --output RUTA --size-mb N.\n";
        return 2;
    }

    booteable::MediaConfig config;
    config.image_path = iso;
    config.mode = booteable::PrepMode::IsoExtract;
    config.device.size_bytes = size_mb * kMib;
    config.device.logical_sector = 512;
    config.format.volume_label = label;
    config.format.quick = true;

    if (scheme_text == "gpt") {
        config.scheme = booteable::PartitionScheme::Gpt;
    } else if (scheme_text == "mbr") {
        config.scheme = booteable::PartitionScheme::Mbr;
    } else {
        std::cerr << "--scheme debe ser gpt o mbr.\n";
        return 2;
    }

    if (target_text == "uefi") {
        config.target = booteable::FirmwareTarget::Uefi;
    } else if (target_text == "bios") {
        config.target = booteable::FirmwareTarget::Bios;
    } else {
        std::cerr << "--target debe ser uefi o bios.\n";
        return 2;
    }

    if (fs_text == "fat32") {
        config.fs = booteable::FileSystemKind::Fat32;
    } else if (fs_text == "fat16") {
        config.fs = booteable::FileSystemKind::Fat16;
    } else {
        std::cerr << "--fs debe ser fat32 o fat16.\n";
        return 2;
    }

    booteable::FileImageSource source;
    std::string error;
    if (!source.open(iso, error)) {
        std::cerr << "No se pudo abrir la ISO: " << error << "\n";
        return 1;
    }

    booteable::ImageProbe inspector;
    booteable::ImageInfo info;
    std::vector<booteable::MediaFile> files;
    if (!inspector.probe(source, info, files, error)) {
        std::cerr << "No se pudo inspeccionar la ISO: " << error << "\n";
        return 1;
    }
    if (!info.has_iso9660) {
        std::cerr << "La entrada no contiene una ISO9660 legible.\n";
        return 1;
    }

    booteable::BootRequest request;
    request.config = config;
    request.available.reserve(files.size());
    for (const booteable::MediaFile& file : files) {
        request.available.push_back(booteable::BootInput{
            file.path, iso, file.source_offset, file.size_bytes});
    }

    const booteable::BootPlan plan = booteable::plan_boot(request);
    if (!plan.ok) {
        std::cerr << "No se puede preparar el arranque: " << plan.error
                  << "\nNo se escribió nada.\n";
        return 1;
    }

    booteable::MediaBuildRequest build;
    build.output = output;
    build.config = config;
    build.boot = plan;
    // Todo el árbol de la ISO se copia al volumen; el plan de arranque
    // reemplaza las entradas de arranque que necesita adaptar.
    build.files.reserve(files.size());
    for (const booteable::MediaFile& file : files) {
        booteable::MediaSourceFile source;
        source.path = file.path;
        source.source_path = iso;
        source.source_offset = file.source_offset;
        source.size_bytes = file.size_bytes;
        build.files.push_back(std::move(source));
    }

    const booteable::MediaBuildResult result =
        booteable::build_media_image(build);
    if (!result.ok) {
        std::cerr << "No se pudo construir el medio: " << result.error
                  << "\n";
        return 1;
    }

    const booteable::PartitionGeometry* partition =
        result.layout.boot_partition();
    std::cout << "Medio extraído: " << output << "\n"
              << "  Esquema: "
              << (config.scheme == booteable::PartitionScheme::Gpt ? "GPT"
                                                                  : "MBR")
              << " · Destino: "
              << (config.target == booteable::FirmwareTarget::Uefi ? "UEFI"
                                                                   : "BIOS")
              << " · FS: "
              << (config.fs == booteable::FileSystemKind::Fat32 ? "FAT32"
                                                                : "FAT16")
              << "\n";
    if (partition != nullptr) {
        std::cout << "  Partición: LBA " << partition->first_lba << " ("
                  << partition->first_lba * result.layout.sector_size / kMib
                  << " MiB)\n";
    }
    std::cout << "  Archivos: " << result.files.size() << "\n"
              << "  Cargador: "
              << (plan.syslinux ? "SYSLINUX (ldlinux.sys)"
                                : "EFI/BOOT/BOOTX64.EFI")
              << "\n"
              << "  Manifiesto: " << result.manifest.manifest_sha256.substr(0, 16)
              << "…\n";
    return 0;
}

std::string outcome_name(booteable::PrepOutcome outcome) {    using booteable::PrepOutcome;
    switch (outcome) {
    case PrepOutcome::Verified:
        return "VERIFICADO";
    case PrepOutcome::VerificationFailed:
        return "VERIFICACIÓN FALLIDA";
    case PrepOutcome::Cancelled:
        return "CANCELADO";
    case PrepOutcome::Incomplete:
        return "INCOMPLETO";
    case PrepOutcome::PermissionDenied:
        return "SIN PERMISOS";
    case PrepOutcome::InvalidTarget:
        return "DESTINO INVÁLIDO";
    case PrepOutcome::Disconnected:
        return "DESCONECTADO";
    case PrepOutcome::InsufficientSpace:
        return "CAPACIDAD INSUFICIENTE";
    case PrepOutcome::BuildError:
        return "ERROR DE IMAGEN";
    case PrepOutcome::DeviceError:
        return "ERROR DE DISPOSITIVO";
    case PrepOutcome::UnmountError:
        return "ERROR AL DESMONTAR";
    case PrepOutcome::None:
    default:
        return "SIN RESULTADO";
    }
}

std::string stage_name(booteable::PrepStage stage) {
    using booteable::PrepStage;
    switch (stage) {
    case PrepStage::Idle:
        return "inactiva";
    case PrepStage::Enumerating:
        return "enumerando";
    case PrepStage::Validating:
        return "validando";
    case PrepStage::Confirming:
        return "confirmando";
    case PrepStage::Building:
        return "construyendo";
    case PrepStage::Unmounting:
        return "desmontando";
    case PrepStage::Opening:
        return "abriendo";
    case PrepStage::Writing:
        return "escribiendo";
    case PrepStage::Syncing:
        return "sincronizando";
    case PrepStage::Verifying:
        return "verificando";
    case PrepStage::Done:
        return "completada";
    case PrepStage::Failed:
        return "falló";
    case PrepStage::Cancelled:
        return "cancelada";
    case PrepStage::Incomplete:
        return "incompleta";
    case PrepStage::Inspecting:
        return "inspeccionando";
    case PrepStage::Planning:
        return "planificando";
    case PrepStage::Partitioning:
        return "particionando";
    case PrepStage::Formatting:
        return "formateando";
    case PrepStage::Copying:
        return "copiando";
    case PrepStage::ConfiguringBoot:
        return "configurando arranque";
    default:
        return "desconocida";
    }
}

void print_safety(const booteable::SafetyReport& report) {
    for (const std::string& reason : report.reasons) {
        std::cerr << "  Rechazo: " << reason << "\n";
    }
    for (const std::string& warning : report.warnings) {
        std::cout << "  Advertencia: " << warning << "\n";
    }
}

bool prompt_confirmation(const booteable::DeviceInfo& device,
                         const booteable::ImageManifest& manifest) {
    std::cout << "\nSe va a sobrescribir " << device.path << " ("
              << device.size_bytes / kMib << " MiB).\n"
              << "  Modelo: " << device.model << "\n"
              << "  Serie: " << device.serial << "\n"
              << "  Imagen: " << manifest.disk_bytes << " bytes · sha256 "
              << manifest.manifest_sha256.substr(0, 16) << "…\n"
              << "Se perderá todo el contenido anterior.\n"
              << "¿Continuar? [s/N]: ";
    std::cout.flush();

    std::string answer;
    if (!std::getline(std::cin, answer)) {
        return false;
    }
    for (char& character : answer) {
        if (character >= 'A' && character <= 'Z') {
            character = static_cast<char>(character - 'A' + 'a');
        }
    }
    return answer == "s" || answer == "si" || answer == "sí" || answer == "y" ||
           answer == "yes";
}

bool resolve_target(const std::string& path, std::uint32_t image_sector,
                    booteable::SysfsBlockDeviceSource& source,
                    booteable::DeviceInfo& device, bool& regular_file,
                    std::string& error) {
    struct stat info {};
    if (::stat(path.c_str(), &info) != 0) {
        error = "No se pudo consultar " + path + ": " + std::strerror(errno);
        return false;
    }

    if (S_ISBLK(info.st_mode)) {
        const std::optional<booteable::DeviceInfo> found = source.refresh(path);
        if (!found) {
            error = path + " no aparece en /sys/block como dispositivo de bloque.";
            return false;
        }
        device = *found;
        regular_file = false;
        return true;
    }

    if (S_ISREG(info.st_mode)) {
        // Destino de prueba: un archivo regular del tamaño exacto de la imagen.
        // No se aplica la política de USB porque no hay hardware que proteger.
        device = booteable::DeviceInfo{};
        device.path = path;
        device.size_bytes = static_cast<std::uint64_t>(info.st_size);
        device.logical_sector = image_sector;
        device.removable = true;
        device.transport = booteable::DeviceTransport::Virtual;
        device.serial = "regular-file";
        device.by_id = path;
        regular_file = true;
        return true;
    }

    error = path + " no es un dispositivo de bloque ni un archivo regular.";
    return false;
}

int command_prepare(const std::vector<std::string>& args) {
    std::string device_path;
    std::string image_path;
    std::string mode_text = "iso";
    std::string scheme_text = "gpt";
    std::string target_text = "uefi";
    std::string fs_text = "fat32";
    std::string label = "BOOTEABLE";
    std::uint64_t cluster = 0;
    std::uint64_t size_mb = 64;
    bool quick = true;
    bool assume_yes = false;

    for (std::size_t index = 0; index < args.size(); ++index) {
        const std::string& option = args[index];
        const bool has_value = index + 1 < args.size();
        if (option == "--device" && has_value) {
            device_path = args[++index];
        } else if (option == "--image" && has_value) {
            image_path = args[++index];
        } else if (option == "--mode" && has_value) {
            mode_text = args[++index];
        } else if (option == "--scheme" && has_value) {
            scheme_text = args[++index];
        } else if (option == "--boot" && has_value) {
            target_text = args[++index];
        } else if (option == "--target" && has_value) {
            target_text = args[++index];
        } else if (option == "--fs" && has_value) {
            fs_text = args[++index];
        } else if (option == "--label" && has_value) {
            label = args[++index];
        } else if (option == "--cluster" && has_value) {
            if (!parse_u64(args[++index], cluster) ||
                cluster > 0xFFFFFFFFull) {
                std::cerr << "--cluster debe ser un número de bytes válido.\n";
                return 2;
            }
        } else if (option == "--size-mb" && has_value) {
            if (!parse_u64(args[++index], size_mb) || size_mb == 0) {
                std::cerr << "--size-mb debe ser un número positivo.\n";
                return 2;
            }
        } else if (option == "--quick") {
            quick = true;
        } else if (option == "--full") {
            quick = false;
        } else if (option == "--yes") {
            assume_yes = true;
        } else {
            std::cerr << "Opción desconocida o sin valor: " << option << "\n";
            return 2;
        }
    }

    if (device_path.empty() || image_path.empty()) {
        std::cerr << "prepare requiere --device RUTA y --image RUTA.\n";
        return 2;
    }

    booteable::MediaConfig config;
    if (mode_text == "builtin") {
        config.mode = booteable::PrepMode::Builtin;
    } else if (mode_text == "raw") {
        config.mode = booteable::PrepMode::Raw;
    } else if (mode_text == "iso") {
        config.mode = booteable::PrepMode::IsoExtract;
    } else {
        std::cerr << "--mode debe ser builtin, raw o iso.\n";
        return 2;
    }
    if (scheme_text == "gpt") {
        config.scheme = booteable::PartitionScheme::Gpt;
    } else if (scheme_text == "mbr") {
        config.scheme = booteable::PartitionScheme::Mbr;
    } else {
        std::cerr << "--scheme debe ser gpt o mbr.\n";
        return 2;
    }
    if (target_text == "uefi") {
        config.target = booteable::FirmwareTarget::Uefi;
    } else if (target_text == "bios") {
        config.target = booteable::FirmwareTarget::Bios;
    } else {
        std::cerr << "--boot debe ser uefi o bios.\n";
        return 2;
    }
    if (fs_text == "fat32") {
        config.fs = booteable::FileSystemKind::Fat32;
    } else if (fs_text == "fat16") {
        config.fs = booteable::FileSystemKind::Fat16;
    } else {
        std::cerr << "--fs debe ser fat32 o fat16.\n";
        return 2;
    }

    // El modo integrado construye su propia imagen desde el EFI incrustado:
    // no debe usar la ISO elegida como archivo de salida.
    config.image_path =
        config.mode == booteable::PrepMode::Builtin ? std::string{} : image_path;
    config.format.volume_label = label;
    config.format.cluster_bytes = static_cast<std::uint32_t>(cluster);
    config.format.quick = quick;
    config.overwrite_confirmed = assume_yes;

    booteable::SysfsBlockDeviceSource source;
    booteable::DeviceInfo device;
    bool regular_file = false;
    bool needs_create = false;
    std::string error;
    std::error_code code;
    if (!std::filesystem::exists(device_path, code) || code) {
        // Destino de prueba aún no creado: se planifica con la geometría que
        // se va a generar. El archivo solo se crea si todo valida.
        device.path = device_path;
        device.by_id = device_path;
        device.serial = "regular-file";
        device.size_bytes = size_mb * kMib;
        device.logical_sector = 512;
        device.removable = true;
        device.transport = booteable::DeviceTransport::Virtual;
        regular_file = true;
        needs_create = true;
    } else if (!resolve_target(device_path, 512, source, device, regular_file,
                               error)) {
        std::cerr << error << "\n";
        return 1;
    }
    config.device = device;

    booteable::ImageInfo image;
    std::vector<booteable::MediaFile> files;
    if (config.mode != booteable::PrepMode::Builtin) {
        booteable::FileImageSource image_source;
        if (!image_source.open(image_path, error)) {
            std::cerr << "No se pudo abrir la imagen: " << error << "\n";
            return 1;
        }
        booteable::ImageProbe probe;
        if (!probe.probe(image_source, image, files, error)) {
            std::cerr << "No se pudo inspeccionar la imagen: " << error << "\n";
            return 1;
        }
    }
    image.path = image_path;

    const booteable::MediaPlanResult planned =
        booteable::make_media_plan(config, image, files);
    if (!planned.ok) {
        std::cerr << "No se puede preparar: " << planned.error
                  << "\nNo se escribió nada.\n";
        return 1;
    }

    if (!regular_file) {
        const booteable::SafetyPolicy policy;
        const booteable::SafetyReport report =
            policy.evaluate_for_write(device, source.system_context());
        print_safety(report);
        if (report.verdict == booteable::SafetyVerdict::Rejected) {
            std::cerr << "El destino fue rechazado; no se escribió nada.\n";
            return 1;
        }
        if (::geteuid() != 0) {
            std::cerr << "Se requieren privilegios para escribir " << device.path
                      << ".\n";
            return 1;
        }
    }
    if (!assume_yes) {
        std::cerr << "Falta --yes: no se creó ni escribió el destino.\n";
        return 1;
    }

    if (needs_create) {
        std::ofstream output(device_path,
                             std::ios::binary | std::ios::trunc);
        if (!output) {
            std::cerr << "No se pudo crear el destino: " << device_path << "\n";
            return 1;
        }
        output.seekp(static_cast<std::streamoff>(device.size_bytes - 1));
        output.write("\0", 1);
        output.close();
        if (!output) {
            std::cerr << "No se pudo fijar el tamaño de " << device_path << "\n";
            return 1;
        }
    }

    std::cout << "Preparando " << device.path << " · modo " << mode_text
              << " · " << scheme_text << " · " << target_text << " · " << fs_text
              << "\n";

    booteable::PrepRunner runner(source);
    std::atomic_bool cancel{false};
    const booteable::PrepResult result = runner.run_media(
        planned.plan, cancel,
        [](const booteable::PrepProgress& progress) {
            std::cerr << "  [" << progress.percent << "%] "
                      << stage_name(progress.stage) << ": " << progress.detail
                      << "\n";
        });

    std::cout << "\nResultado: " << outcome_name(result.outcome) << "\n"
              << "  Etapa: " << stage_name(result.failed_stage) << "\n"
              << "  Mensaje: " << result.message << "\n"
              << "  Bytes escritos: " << result.bytes_written << "\n"
              << "  Sincronizado: " << (result.synchronized ? "sí" : "no")
              << "\n"
              << "  Verificado: " << (result.verified ? "sí" : "no") << "\n"
              << "  Imagen sha256: " << result.image_sha256 << "\n"
              << "  Dispositivo sha256: " << result.device_sha256 << "\n";

    return result.outcome == booteable::PrepOutcome::Verified ? 0 : 1;
}

int command_flash(const std::vector<std::string>& args) {
    std::string device_path;
    std::string image_path;
    bool assume_yes = false;

    for (std::size_t index = 0; index < args.size(); ++index) {
        const std::string& option = args[index];
        if (option == "--yes") {
            assume_yes = true;
        } else if (option == "--device") {
            if (index + 1 >= args.size()) {
                std::cerr << "Falta el valor de --device.\n";
                return 2;
            }
            device_path = args[++index];
        } else if (option == "--image") {
            if (index + 1 >= args.size()) {
                std::cerr << "Falta el valor de --image.\n";
                return 2;
            }
            image_path = args[++index];
        } else {
            std::cerr << "Opción desconocida: " << option << "\n";
            return 2;
        }
    }

    if (device_path.empty() || image_path.empty()) {
        std::cerr << "flash requiere --device RUTA y --image RUTA.\n";
        return 2;
    }

    booteable::ImageManifest manifest;
    std::string error;
    const booteable::ImageVerifier verifier;
    if (!verifier.verify(image_path, manifest, error)) {
        std::cerr << "La imagen no verifica: " << error << "\n";
        return 1;
    }

    std::uint32_t image_sector = 0;
    if (!booteable::detect_image_sector_size(image_path, image_sector, error)) {
        std::cerr << "No se pudo detectar el sector de la imagen: " << error
                  << "\n";
        return 1;
    }

    booteable::SysfsBlockDeviceSource source;
    booteable::DeviceInfo device;
    bool regular_file = false;
    if (!resolve_target(device_path, image_sector, source, device,
                        regular_file, error)) {
        std::cerr << error << "\n";
        return 1;
    }

    if (device.size_bytes != manifest.disk_bytes) {
        std::cerr << "La imagen mide " << manifest.disk_bytes
                  << " bytes y el destino " << device.size_bytes
                  << " bytes; deben coincidir. Usá --size-mb al construir.\n";
        return 1;
    }
    if (!regular_file && device.logical_sector != image_sector) {
        std::cerr << "La imagen usa sectores de " << image_sector
                  << " bytes y el destino de " << device.logical_sector
                  << "; construí la imagen con --sector-size "
                  << device.logical_sector << ".\n";
        return 1;
    }

    if (regular_file) {
        std::cout << "Destino de prueba: archivo regular " << device.path
                  << " (" << device.size_bytes / kMib << " MiB).\n";
    } else {
        const booteable::SafetyPolicy policy;
        const booteable::SafetyReport report = policy.evaluate_for_write(
            device, source.system_context());
        print_safety(report);
        if (report.verdict == booteable::SafetyVerdict::Rejected) {
            std::cerr << "El destino fue rechazado; no se escribió nada.\n";
            return 1;
        }
        if (::geteuid() != 0) {
            std::cerr << "Se requieren privilegios para escribir "
                      << device.path << ". Ejecutá `sudo ./build/booteable-image"
                      << " flash ...`.\n";
            return 1;
        }
    }

    if (!assume_yes && !prompt_confirmation(device, manifest)) {
        std::cout << "Cancelado por el usuario; no se abrió el dispositivo.\n";
        return 1;
    }

    booteable::PosixDeviceWriter writer;
    booteable::MountManager mounts;
    booteable::FlashCallbacks callbacks;
    if (!regular_file) {
        callbacks.refresh = [&source](const std::string& path) {
            return source.refresh(path);
        };
    }
    callbacks.progress = [](const booteable::PrepProgress& progress) {
        std::cerr << "  [" << progress.percent << "%] " << progress.detail
                  << "\n";
    };

    const booteable::PrepResult result = booteable::flash_image_to_device(
        device, image_path, manifest, writer, mounts, callbacks);

    std::cout << "\nResultado: " << outcome_name(result.outcome) << "\n"
              << "  Etapa: " << stage_name(result.failed_stage) << "\n"
              << "  Mensaje: " << result.message << "\n"
              << "  Bytes escritos: " << result.bytes_written << "\n"
              << "  Sincronizado: " << (result.synchronized ? "sí" : "no")
              << "\n"
              << "  Verificado: " << (result.verified ? "sí" : "no") << "\n"
              << "  Imagen sha256: " << result.image_sha256 << "\n"
              << "  Dispositivo sha256: " << result.device_sha256 << "\n";

    return result.outcome == booteable::PrepOutcome::Verified ? 0 : 1;
}

} // namespace

int main(int argc, char** argv) {
    const std::vector<std::string> args(argv + 1, argv + argc);

    if (args.empty() || args[0] == "--help" || args[0] == "-h") {
        print_usage();
        return args.empty() ? 2 : 0;
    }

    if (args[0] == "--version") {
        std::cout << "booteable-image " BOOTEABLE_VERSION "\n";
        return 0;
    }

    const std::vector<std::string> rest(args.begin() + 1, args.end());
    if (args[0] == "build") {
        return command_build(rest);
    }
    if (args[0] == "verify") {
        return command_verify(rest);
    }
    if (args[0] == "inspect") {
        return command_inspect(rest);
    }
    if (args[0] == "media") {
        return command_media(rest);
    }
    if (args[0] == "flash") {
        return command_flash(rest);
    }
    if (args[0] == "prepare") {
        return command_prepare(rest);
    }

    std::cerr << "Comando desconocido: " << args[0] << "\n";
    print_usage();
    return 2;
}
