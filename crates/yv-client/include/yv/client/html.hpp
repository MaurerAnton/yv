#pragma once

// yv-client/html.hpp: парсеры PEP 503 HTML Simple Index, PEP 691 JSON Simple API
// и PEP 658 / ОР714 `.metadata` sidecar (порт uv-client/src/html.rs).

#include "yv/pep440.hpp"
#include "yv/pypi_types.hpp"
#include "yv/redacted.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace yv::client {

// ============================================================
// HTML-атрибут и узел ссылки (общая база для PEP 503 и find-links)
// ============================================================

/// Один разобранный HTML-тег с набором атрибутов.
struct HtmlTag {
    std::string name;  // в нижнем регистре
    std::vector<std::pair<std::string, std::optional<std::string>>> attributes;

    /// Найти значение атрибута без учёта регистра имени.
    /// Возвращает `std::nullopt`, если атрибут отсутствует или задан без значения (`<a disabled>`).
    std::optional<std::string_view> attr_value(std::string_view attr_name) const;

    ///Проверить присутствие булевого атрибута без учёта регистра (даже без значения).
    bool has_attr(std::string_view attr_name) const;
};

/// Разобрать все HTML-теги из документа (в порядке появления).
std::vector<HtmlTag> parse_html_tags(std::string_view html);

// ============================================================
// SimpleDetailHTML — результат разбора PEP 503 HTML
// ============================================================

struct SimpleDetailHTML {
    /// Статус проекта PEP 792 (`<meta name="pypi:project-status">`).
    yv::pypi::ProjectStatus project_status;
    /// Базовый URL для разрешения относительных ссылок (`<base href>` или URL страницы).
    yv::pypi::BaseUrl base;
    /// Файлы проекта в порядке появления на странице.
    std::vector<yv::pypi::SimpleMetadatum> files;

    /// Разобрать HTML-страницу Simple API относительно URL `url`.
    static SimpleDetailHTML parse(std::string_view text, const yv::DisplaySafeUrl& url);

    /// Разобрать HTML-страницу по строковому URL.
    static SimpleDetailHTML parse(std::string_view text, std::string_view url);
};

/// Удобная функция: `parse_simple_html(html, base_url)`.
std::optional<SimpleDetailHTML> parse_simple_html(std::string_view html,
                                                  std::string_view base_url);

// ============================================================
// SimpleDetailJson — обёртка разбора PEP 691 JSON с поддержкой base URL
// ============================================================

struct SimpleDetailJson {
    yv::pypi::SimpleJson simple;
    yv::pypi::BaseUrl base;

    /// Разобрать JSON-ответ PEP 691 относительно `base_url`.
    static SimpleDetailJson parse(std::string_view json_str,
                                  const yv::DisplaySafeUrl& base_url);

    /// Разобрать JSON-ответ PEP 691 по строковому `base_url`.
    static SimpleDetailJson parse(std::string_view json_str, std::string_view base_url);
};

/// Удобная функция: `parse_simple_json(json, base_url)`.
std::optional<SimpleDetailJson> parse_simple_json(std::string_view json_str,
                                                  std::string_view base_url);

// ============================================================
// Извлечение имени файла и URL метаданных PEP 658 / PEP 714
// ============================================================

/// Извлечь имя файла из URL (последний сегмент пути после '/' до '?' и '#').
std::optional<std::string> filename_from_url(std::string_view url);

/// Построить URL `.metadata` sidecar для URL дистрибутива (PEP 658 / PEP 714).
/// Отбрасывает `#fragment` и query, добавляет суффикс `.metadata`.
std::string dist_info_metadata_url(std::string_view dist_url);

/// Проверить, известен ли хэш `.metadata` из Simple API (PEP 658 / PEP 714).
std::optional<yv::pypi::Hashes> metadata_hashes_from_field(
    const std::optional<yv::pypi::CoreMetadataField>& field);

// ============================================================
// Вспомогательные разборщики полей PEP 503
// ============================================================

/// Разобрать `data-requires-python` в `VersionSpecifiers`.
std::optional<yv::VersionSpecifiers> parse_requires_python_attr(std::string_view raw);

/// Разобрать значение `data-dist-info-metadata` / `data-core-metadata`.
/// Принимает "true"/"false" либо строку хеша `sha256=...`.
yv::pypi::CoreMetadataField parse_core_metadata_attr(std::string_view raw);

/// Разобрать `data-yanked` (отсутствие -> nullopt; пустое значение -> true; текст -> reason).
std::optional<yv::pypi::Yanked> parse_yanked_attr(std::optional<std::string_view> raw);

/// Разобрать HTML-ссылки `<a href="...">text</a>` для `FlatIndex` и `find-links`.
struct FlatLink {
    std::string url;
    std::string text;
};

std::vector<FlatLink> parse_html_links(std::string_view html,
                                       std::string_view base_url = {});

} // namespace yv::client
