#pragma once

// yv-settings/parse.hpp: вспомогательные функции разбора значений toml11
// (строки, булевы флаги, числа, массивы, Index, Requirement, PackageName) и запись предупреждений.

#include "yv/normalize.hpp"
#include "yv/pep508.hpp"
#include "yv/settings/options.hpp"
#include "yv/workspace/sources.hpp"

#include <toml.hpp>

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace yv::settings::detail {

/// Читатель значений TOML с накоплением предупреждений о неизвестных ключах.
struct TomlReader {
    std::vector<std::string>* warnings{nullptr};

    void warn_unknown(std::string_view key, std::string_view origin_name, std::string_view section = {}) const;
    void warn_invalid(std::string_view key, std::string_view detail) const;
    void warn_ignored(std::string_view key, std::string_view origin_name) const;

    /// Извлечь необязательную строку по ключу.
    std::optional<std::string> read_string(const ::toml::table& tbl, std::string_view key) const;
    /// Извлечь необязательное булево значение.
    std::optional<bool> read_bool(const ::toml::table& tbl, std::string_view key) const;
    /// Извлечь необязательное целое беззнаковое (uint32).
    std::optional<std::uint32_t> read_u32(const ::toml::table& tbl, std::string_view key) const;
    /// Извлечь необязательный массив строк.
    std::optional<std::vector<std::string>> read_string_array(const ::toml::table& tbl,
                                                              std::string_view key) const;
    /// Извлечь необязательный массив нормализованных имён пакетов.
    std::optional<std::vector<yv::PackageName>> read_package_array(const ::toml::table& tbl,
                                                                   std::string_view key) const;
    /// Извлечь необязательный массив PEP 508 требований.
    std::optional<std::vector<yv::Requirement>> read_requirement_array(const ::toml::table& tbl,
                                                                       std::string_view key) const;
    /// Извлечь необязательные config-settings (таблица package -> массив key/value).
    std::optional<std::map<std::string, std::vector<std::string>>> read_config_settings(
        const ::toml::table& tbl, std::string_view key) const;
    /// Извлечь необязательный один или массив индексов.
    std::optional<std::vector<yv::workspace::Index>> read_indexes(const ::toml::table& tbl,
                                                                  std::string_view key) const;
    /// Извлечь необязательный одиночный индекс (`default-index`).
    std::optional<yv::workspace::Index> read_single_index(const ::toml::table& tbl,
                                                          std::string_view key) const;
};

/// Разобрать вложенную секцию `[pip]` из uv.toml / [tool.uv].
void apply_pip_subsection(const ::toml::table& sub,
                          const TomlReader& reader,
                          Options& out,
                          std::set<std::string>& known);

/// Разобрать вложенную секцию `[resolver]`, `[install]`, `[publish]`,
/// `[python]`, `[cache]`, `[network]` или `[tls]` с проверкой известных ключей.
void apply_subsection(const ::toml::table& sub,
                      std::string_view section,
                      std::string_view origin_name,
                      const TomlReader& reader,
                      Options& out);

/// Разобрать произвольную TOML-таблицу в структуру Options (uv.toml / [tool.uv] / [tool.yv]).
Options parse_options_table(const ::toml::table& tbl,
                            std::string_view origin_name,
                            bool is_pyproject_section = false);

/// Разобрать строку TOML в таблицу с генерацией понятной ошибки.
::toml::table parse_toml_or_throw(std::string_view content, std::string_view origin_name);

/// Прочитать файл целиком в строку (возвращает std::nullopt, если файл не существует).
std::optional<std::string> try_read_file(const std::filesystem::path& path);

/// Разобрать корневую таблицу `uv.toml` / `yv.toml`.
Options parse_uv_toml_table(const ::toml::table& root, std::string_view origin_name);

/// Разобрать секцию `[tool.uv]` / `[tool.yv]` из корневой таблицы `pyproject.toml`.
std::optional<Options> parse_pyproject_table(const ::toml::table& root,
                                             std::filesystem::path* origin_out = nullptr);

/// Собрать предупреждения о маскировании полей `[tool.uv]` локальным `uv.toml` / `yv.toml`.
void collect_masked_fields_warnings(const std::filesystem::path& dir,
                                    std::vector<std::string>* warnings);

} // namespace yv::settings::detail
