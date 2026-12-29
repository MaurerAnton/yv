#pragma once

// yv-lock: экспорт lock-файла в requirements.txt, PEP 751 pylock.toml и CycloneDX 1.5 SBOM.

#include "yv/lock/model.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace yv::lock {

enum class ExportFormat : std::uint8_t {
    RequirementsTxt,
    PylockToml,
    CycloneDxJson,
    CycloneDxXml,
};

struct ExportOptions {
    ExportFormat format{ExportFormat::RequirementsTxt};
    bool include_hashes{true};
    bool include_header{true};
    bool include_annotations{true};
    bool include_dev{false};
    bool include_optional{false};
    std::vector<std::string> extras;
    std::vector<std::string> groups;
    bool no_emit_project{false};
    bool no_emit_workspace{false};
    bool no_emit_packages{false};
    bool frozen{false};
    std::string custom_header;
};

/// Экспорт в формат `requirements.txt` (-e ., `name==version`, `; marker`, `--hash=sha256:...`, `# via ...`).
std::string export_requirements_txt(const Lock& lock,
                                    const ExportOptions& options = ExportOptions{});

/// Экспорт в стандартный формат **PEP 751 `pylock.toml`** (`lock-version = "1.0"`, `created-by = "yv"`).
std::string export_pylock_toml(const Lock& lock,
                               const ExportOptions& options = ExportOptions{});

/// Экспорт в **CycloneDX 1.5 JSON SBOM** (`bomFormat: "CycloneDX"`, `specVersion: "1.5"`, `purl: "pkg:pypi/..."`).
std::string export_cyclonedx(const Lock& lock,
                             const ExportOptions& options = ExportOptions{});

} // namespace yv::lock
