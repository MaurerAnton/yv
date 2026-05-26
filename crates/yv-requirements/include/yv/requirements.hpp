#pragma once
#include <string>
#include <string_view>
#include <vector>
#include <optional>
#include <fstream>
#include <filesystem>
#include "yv/pep508.hpp"
#include "yv/normalize.hpp"

namespace yv::requirements {

/// A single requirement line from a requirements.txt or pyproject.toml
struct RequirementsEntry {
    std::string raw;
    std::string name;
    std::optional<std::string> version_spec;
    std::optional<std::string> marker;
    std::vector<std::string> extras;
    std::vector<std::string> hashes;
    bool editable{false};
    std::optional<std::string> path;
    std::optional<std::string> url;

    static std::optional<RequirementsEntry> parse(std::string_view line);
};

/// Parsed requirements specification
struct RequirementsSpecification {
    std::vector<RequirementsEntry> requirements;
    std::vector<RequirementsEntry> constraints;
    std::vector<RequirementsEntry> overrides;

    static RequirementsSpecification from_file(const std::filesystem::path& path);
    static RequirementsSpecification from_toml(const std::string& content);
    static RequirementsSpecification from_requirements_txt(const std::string& content);

    bool empty() const {
        return requirements.empty() && constraints.empty() && overrides.empty();
    }
};

} // namespace yv::requirements
