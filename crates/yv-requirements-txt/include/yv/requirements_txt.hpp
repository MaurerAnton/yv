#pragma once
// yv-requirements-txt: парсер и рекурсивный резолвер файлов requirements.txt
// (1:1 порт upstream crates/uv-requirements-txt 0.14.0).

#include "yv/configuration.hpp"
#include "yv/distribution_types.hpp"
#include "yv/errors.hpp"
#include "yv/normalize.hpp"
#include "yv/pep508.hpp"
#include "yv/pypi_types.hpp"
#include "yv/redacted.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace yv::requirements_txt {

// ============================================================
// UnquoteError — ошибки снятия POSIX-кавычек (shquote.rs)
// ============================================================

struct UnquoteError {
    enum class Kind : std::uint8_t {
        UnterminatedSingleQuote,
        UnterminatedDoubleQuote,
    };

    Kind kind{Kind::UnterminatedSingleQuote};
    std::size_t char_cursor{0};
    std::size_t byte_cursor{0};

    std::string to_string() const;
};

// ============================================================
// MakeEditableError — ошибка перевода требования в editable
// ============================================================

struct MakeEditableError : std::runtime_error {
    enum class Kind : std::uint8_t {
        Registry,
        InvalidUrl,
    };

    Kind kind{Kind::Registry};

    explicit MakeEditableError(Kind k, std::string msg);

    Hints hints() const;
    std::string to_string() const { return std::string(what()) + "; " + hints().to_string(); }
};

// ============================================================
// RequirementOrigin — источник строки в файле или pyproject.toml
// ============================================================

struct RequirementOrigin {
    std::filesystem::path file;
    std::size_t line{0};    // 1-based, 0 если неизвестно
    std::size_t column{1};  // 1-based

    bool has_file() const noexcept { return !file.empty(); }
    std::string to_string() const;

    bool operator==(const RequirementOrigin&) const = default;
};

// ============================================================
// RequirementsTxtRequirement — именованное или безымянное требование
// ============================================================

class RequirementsTxtRequirement {
public:
    enum class Kind : std::uint8_t {
        Named,
        Unnamed,
    };

    RequirementsTxtRequirement() = default;

    static RequirementsTxtRequirement named(yv::Requirement req,
                                            std::optional<yv::VerbatimUrl> url = std::nullopt,
                                            std::optional<std::string> subdirectory = std::nullopt,
                                            std::optional<RequirementOrigin> origin = std::nullopt);

    static RequirementsTxtRequirement unnamed(std::string url,
                                             std::optional<std::string> subdirectory = std::nullopt,
                                             std::optional<RequirementOrigin> origin = std::nullopt);

    /// Разбор строки требования из requirements.txt (PEP 508 + direct URL/VCS).
    static RequirementsTxtRequirement parse(std::string_view input,
                                            const std::filesystem::path& working_dir,
                                            bool editable = false);

    Kind kind() const noexcept { return kind_; }
    bool is_named() const noexcept { return kind_ == Kind::Named; }
    bool is_unnamed() const noexcept { return kind_ == Kind::Unnamed; }

    const yv::Requirement& requirement() const;
    std::optional<yv::VerbatimUrl> direct_url() const;
    std::optional<std::string> subdirectory() const;
    std::optional<RequirementOrigin> origin() const noexcept { return origin_; }

    void set_origin(RequirementOrigin origin) { origin_ = std::move(origin); }
    RequirementsTxtRequirement with_origin(RequirementOrigin origin) const;

    /// Перевод требования в editable (только локальная директория или VCS-URL).
    void make_editable();
    bool is_editable() const noexcept { return editable_; }

    /// Имя пакета (если именованное или извлечено из URL/path).
    std::string name() const;

    std::string raw_string() const { return raw_; }
    std::string to_string() const;

    bool operator==(const RequirementsTxtRequirement&) const = default;

private:
    Kind kind_{Kind::Named};
    yv::Requirement requirement_{};
    std::optional<yv::VerbatimUrl> url_;
    std::optional<std::string> subdirectory_;
    std::optional<RequirementOrigin> origin_;
    bool editable_{false};
    std::string raw_;
};

// ============================================================
// PipOptions — глобальные опции, извлекаемые из requirements.txt
// ============================================================

struct PipOptions {
    std::optional<std::string> index_url;
    std::vector<std::string> extra_index_urls;
    bool no_index{false};
    std::vector<std::string> find_links;
    std::vector<std::string> trusted_hosts;
    bool pre{false};
    bool no_deps{false};
    bool no_cache_dir{false};
    bool require_hashes{false};
    bool system{false};
    bool break_system_packages{false};
    std::optional<std::string> no_binary;
    std::optional<std::string> only_binary;
    std::optional<std::string> python_version;
    std::optional<std::string> platform;
    std::optional<std::string> implementation;
    std::optional<std::string> abi;

    void merge_from(const PipOptions& other);

    bool operator==(const PipOptions&) const = default;
};

// ============================================================
// RequirementEntry — запись требования с метаданными
// ============================================================

struct RequirementEntry {
    RequirementsTxtRequirement requirement;
    std::vector<std::string> hashes;  // например, "sha256:abcdef..."
    bool editable{false};
    std::optional<RequirementOrigin> origin;
    PipOptions local_options;

    std::string raw_requirement() const { return requirement.raw_string(); }
    std::string name() const { return requirement.name(); }

    /// Преобразовать в yv::dist::Requirement с источником.
    yv::dist::Requirement to_dist_requirement() const;

    bool operator==(const RequirementEntry&) const = default;
};

// ============================================================
// Ошибки парсера и резолвера requirements.txt
// ============================================================

struct RequirementsTxtParserError : std::runtime_error {
    enum class Kind : std::uint8_t {
        Io,
        InvalidRequirement,
        UnsupportedOption,
        InvalidOption,
        UnsupportedUrl,
        RecursiveCycle,
        MissingFile,
        EditablesNotSupported,
    };

    Kind kind{Kind::InvalidRequirement};
    std::filesystem::path file;
    std::size_t line{0};
    std::size_t column{0};
    std::string detail;

    RequirementsTxtParserError(Kind k,
                               std::string msg,
                               std::filesystem::path f = {},
                               std::size_t ln = 0,
                               std::size_t col = 0,
                               std::string det = {});

    std::string to_string() const;
};

// ============================================================
// RequirementsTxt — разобранный файл requirements.txt
// ============================================================

class RequirementsTxt {
public:
    RequirementsTxt() = default;

    /// Разбор локального файла requirements.txt с рекурсивной обработкой -r / -c.
    static RequirementsTxt parse(const std::filesystem::path& path,
                                 const std::filesystem::path& working_dir);

    /// Разбор строки (без дискового ввода-вывода).
    static RequirementsTxt parse_str(std::string_view content,
                                     const std::filesystem::path& working_dir,
                                     const std::filesystem::path& relative_to = {});

    const std::vector<RequirementEntry>& requirements() const noexcept { return requirements_; }
    const std::vector<RequirementEntry>& constraints() const noexcept { return constraints_; }
    const std::vector<RequirementEntry>& editables() const noexcept { return editables_; }
    const PipOptions& pip_options() const noexcept { return pip_options_; }

    /// Все записи (requirements + editables + constraints) в порядке чтения.
    std::vector<RequirementEntry> all_entries() const;

    bool is_empty() const noexcept {
        return requirements_.empty() && constraints_.empty() && editables_.empty();
    }
    std::size_t len() const noexcept {
        return requirements_.size() + constraints_.size() + editables_.size();
    }

    /// Разделить файл на логические строки (с учётом `\` продолжений и комментариев).
    struct LogicalLine {
        std::string text;
        std::size_t line_number{1};  // 1-based номер первой строки
        std::size_t column{1};       // 1-based колонка начала текста
        bool continued{false};
    };
    static std::vector<LogicalLine> split_logical_lines(std::string_view content);

    /// Снять кавычки POSIX shell (shquote.rs).
    static std::optional<std::string> unquote(std::string_view source, UnquoteError* err = nullptr);

    std::vector<RequirementEntry>& requirements_mut() noexcept { return requirements_; }
    std::vector<RequirementEntry>& constraints_mut() noexcept { return constraints_; }
    std::vector<RequirementEntry>& editables_mut() noexcept { return editables_; }
    PipOptions& pip_options_mut() noexcept { return pip_options_; }

private:
    std::vector<RequirementEntry> requirements_;
    std::vector<RequirementEntry> constraints_;
    std::vector<RequirementEntry> editables_;
    PipOptions pip_options_;
};

// ============================================================
// Вспомогательные функции разбора строк
// ============================================================

/// Разобрать строку `--hash=algo:digest` или `--hash algo:digest`.
std::optional<std::string> parse_hash_option(std::string_view value);

/// Проверить, является ли строка VCS-URL (git+, hg+, svn+, bzr+).
bool is_vcs_url(std::string_view s);

/// Проверить, является ли строка прямой URL или локальным путём.
bool is_direct_url_or_path(std::string_view s);

/// Разбить строку с учётом кавычек и пробелов (для опций requirements.txt).
std::vector<std::string> split_shell_tokens(std::string_view line);

} // namespace yv::requirements_txt
