#pragma once
#include <string>
#include <vector>
#include <optional>
#include <filesystem>

namespace yv::scripts {

/// PEP 723 inline script metadata
struct Pep723Metadata {
    std::vector<std::string> dependencies;
    std::string python_version;
    std::string script_content;
    bool is_pep723{false};
};

/// Parse a PEP 723 script
class Pep723Script {
public:
    static std::optional<Pep723Metadata> parse(const std::string& content);
    static std::optional<Pep723Metadata> parse_file(const std::filesystem::path& path);
    static bool is_pep723(const std::string& content);
};

/// PEP 723 error types
enum class Pep723ErrorKind { InvalidSyntax, MissingMetadata, InvalidVersion, InvalidDependency };
struct Pep723Error { Pep723ErrorKind kind; std::string message; size_t line{0}; };

} // namespace yv::scripts
