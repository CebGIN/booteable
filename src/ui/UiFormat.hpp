#ifndef BOOTEABLE_UI_UIFORMAT_HPP
#define BOOTEABLE_UI_UIFORMAT_HPP

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "domain/Types.hpp"

namespace booteable::ui {

// Severidad del mensaje de estado de la pantalla principal. El color no puede
// depender solo del texto: un error y una pista se ven distinto.
enum class StatusLevel {
    Hint,
    Info,
    Success,
    Warning,
    Error,
};

// Color del terminal (nombre aceptado por Guayaba) para una severidad.
std::string status_color(StatusLevel level);

// Formato de tamaños para la TUI: unidades binarias con un decimal a partir de
// MiB, y bytes exactos por debajo. Nunca imprime "0 B" para un valor no nulo.
std::string format_bytes(std::uint64_t bytes);

// Recorta un SHA-256 a un prefijo legible y agrega "..." cuando sobra.
std::string short_hash(const std::string& hash, std::size_t prefix = 12);

// Etiquetas en español para las etapas y los resultados del dominio.
std::string stage_label(PrepStage stage);
std::string outcome_label(PrepOutcome outcome);

// Color del terminal (nombre aceptado por Guayaba) para un resultado. Los
// estados incompletos o cancelados se muestran en ámbar, nunca en verde.
std::string outcome_color(PrepOutcome outcome);

std::string verdict_label(SafetyVerdict verdict);
std::string verdict_color(SafetyVerdict verdict);
std::string transport_label(DeviceTransport transport);

// Una línea por partición montada, o "Sin montajes" si no hay ninguna.
std::string describe_mounts(const DeviceInfo& device);

// Texto de la lista de dispositivos del panel izquierdo.
std::string device_row(const DeviceInfo& device);

// Estado de una etapa dentro de la checklist de progreso:
// "[x] hecha", "[>] en curso" o "[ ] pendiente".
std::string progress_step(PrepStage current, PrepStage step);

// Pasos visibles del wizard. El orden es el del recorrido del usuario, no el de
// PrepStage: la construcción de la imagen cubre Particionar y Formatear.
enum class WizardStep {
    Detect = 1,
    Partition = 2,
    Format = 3,
    Write = 4,
    Sync = 5,
    Verify = 6,
};

constexpr int kWizardStepCount = 6;

int wizard_step_number(WizardStep step);
std::string wizard_step_label(WizardStep step);
std::string wizard_step_description(WizardStep step);
std::string wizard_phase_label(WizardStep step);
std::string wizard_kicker(WizardStep step);

// Paso que corresponde a una etapa real. La UI decide el caso ambiguo de
// Validating después de Building: antes es preparación, después es escritura.
WizardStep wizard_step_for_stage(PrepStage stage);

// Etiqueta del paso fallido para ResultScene. Building no distingue si falló la
// GPT o el FAT32, así que se informa la fase completa.
std::string wizard_failed_label(PrepStage stage);

// Indicador compacto de seis celdas: "[##>---]" para el paso actual 3.
std::string wizard_dots(WizardStep current);

// --- Etiquetas de la UI simple de la parte 2 -----------------------------------
// Se usan tanto en la pantalla de selección como en la confirmación. Son solo
// texto: la decisión de qué opción está disponible la toma el dominio.
std::string mode_label(PrepMode mode);
std::string scheme_label(PartitionScheme scheme);
std::string target_label(FirmwareTarget target);
std::string filesystem_label(FileSystemKind fs);
std::string cluster_label(std::uint32_t cluster_bytes);
std::string format_mode_label(bool quick);
std::string image_kind_label(ImageKind kind);
std::string boot_label(BootSupport boot);

} // namespace booteable::ui

#endif // BOOTEABLE_UI_UIFORMAT_HPP
