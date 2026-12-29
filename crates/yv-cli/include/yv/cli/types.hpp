#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace yv::cli {

// Общие перечисления и типы для CLI-интерфейса (паритет с uv 0.14.0).

enum class ColorChoice {
    Auto,
    Always,
    Never,
};

enum class PythonPreference {
    OnlyManaged,
    Managed,
    System,
    OnlySystem,
};

enum class PythonDownloads {
    Automatic,
    Manual,
    Never,
};

enum class IndexStrategy {
    FirstIndex,
    UnsafeFirstMatch,
    UnsafeBestMatch,
};

enum class KeyringProviderType {
    Disabled,
    Subprocess,
    Import,
};

enum class ResolutionMode {
    Highest,
    Lowest,
    LowestDirect,
};

enum class PrereleaseMode {
    Disallow,
    Allow,
    IfNecessary,
    Explicit,
    IfNecessaryOrExplicit,
};

enum class ForkStrategy {
    Fewest,
    RequiresPython,
};

enum class LinkMode {
    Clone,
    Copy,
    Hardlink,
    Symlink,
};

enum class TorchMode {
    Auto,
    Cpu,
    Cu118,
    Cu124,
    Cu126,
    Cu128,
    Cu129,
    Cu130,
    Rocm63,
    Rocm64,
    Rocm65,
};

enum class ExportFormat {
    RequirementsTxt,
    Pylock,
    CycloneDx15,
};

enum class AuditOutputFormat {
    Text,
    Json,
    Sarif,
};

enum class VersionOutputFormat {
    Text,
    Json,
};

enum class VersionBump {
    Major,
    Minor,
    Patch,
    Stable,
    Alpha,
    Beta,
    Rc,
    Post,
    Dev,
};

enum class ListFormat {
    Columns,
    Freeze,
    Json,
};

enum class CacheSizeOutputFormat {
    Auto,
    Human,
    Machine,
};

enum class PipCompileFormat {
    RequirementsTxt,
    Pylock,
};

enum class TreeFormat {
    Text,
    Json,
};

enum class SyncFormat {
    Text,
    Json,
};

enum class AddBoundsKind {
    Lower,
    Major,
    Minor,
    Exact,
    Disallow,
};

enum class AnnotationStyle {
    Split,
    Line,
};

enum class ProjectBuildBackend {
    Uv,
    UvBuild,
    Hatchling,
    Flit,
    Setuptools,
    Maturin,
    Pdm,
    Poetry,
    None,
};

enum class AuthorFrom {
    Auto,
    None,
};

enum class VersionControlSystem {
    Git,
    None,
};

enum class TrustedPublishing {
    Automatic,
    Always,
    Never,
};

enum class ShellKind {
    Bash,
    Zsh,
    Fish,
    Elvish,
    PowerShell,
    NuShell,
};

enum class AuthServiceKind {
    PyPi,
    Custom,
};

// Вспомогательные функции разбора строковых значений в перечисления.
std::optional<ColorChoice> parse_color_choice(std::string_view value);
std::optional<PythonPreference> parse_python_preference(std::string_view value);
std::optional<PythonDownloads> parse_python_downloads(std::string_view value);
std::optional<IndexStrategy> parse_index_strategy(std::string_view value);
std::optional<KeyringProviderType> parse_keyring_provider(std::string_view value);
std::optional<ResolutionMode> parse_resolution_mode(std::string_view value);
std::optional<PrereleaseMode> parse_prerelease_mode(std::string_view value);
std::optional<ForkStrategy> parse_fork_strategy(std::string_view value);
std::optional<LinkMode> parse_link_mode(std::string_view value);
std::optional<TorchMode> parse_torch_mode(std::string_view value);
std::optional<ExportFormat> parse_export_format(std::string_view value);
std::optional<AuditOutputFormat> parse_audit_output_format(std::string_view value);
std::optional<VersionBump> parse_version_bump(std::string_view value);
std::optional<ListFormat> parse_list_format(std::string_view value);
std::optional<ShellKind> parse_shell_kind(std::string_view value);
std::optional<AddBoundsKind> parse_add_bounds(std::string_view value);
std::optional<ProjectBuildBackend> parse_build_backend_name(std::string_view value);
std::optional<TrustedPublishing> parse_trusted_publishing(std::string_view value);
std::optional<AuthorFrom> parse_author_from(std::string_view value);
std::optional<VersionControlSystem> parse_vcs(std::string_view value);

// Имена значений для вывода в справке и сериализации.
std::string_view shell_kind_name(ShellKind kind);
std::string_view color_choice_name(ColorChoice choice);
std::string_view index_strategy_name(IndexStrategy strategy);
std::string_view resolution_mode_name(ResolutionMode mode);
std::string_view prerelease_mode_name(PrereleaseMode mode);
std::string_view fork_strategy_name(ForkStrategy strategy);
std::string_view link_mode_name(LinkMode mode);
std::string_view export_format_name(ExportFormat fmt);
std::string_view audit_output_format_name(AuditOutputFormat fmt);
std::string_view version_bump_name(VersionBump bump);

// Разделение строки на список значений (по запятой или пробелу).
std::vector<std::string> split_comma_list(std::string_view input);

}  // namespace yv::cli
