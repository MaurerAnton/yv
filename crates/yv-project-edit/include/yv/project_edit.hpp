#pragma once
// yv-project-edit: редактирование `pyproject.toml` с сохранением форматирования.
// 1:1 порт upstream crates/uv-project-edit (PyProjectTomlMut).

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace yv::project_edit {

// ============================================================================
// Ошибки и вспомогательные типы
// ============================================================================

/// Тип цели для редактирования зависимостей.
enum class DependencyTarget : uint8_t {
    Script,
    PyProjectToml,
};

/// Вид результата редактирования массива TOML.
struct ArrayEdit {
    enum class Kind : uint8_t { Update, Add };

    Kind kind{Kind::Add};
    size_t index{0};

    bool is_update() const noexcept { return kind == Kind::Update; }
    bool is_add() const noexcept { return kind == Kind::Add; }

    bool operator==(const ArrayEdit& other) const noexcept = default;
};

/// Вид ошибки редактирования `pyproject.toml`.
enum class ProjectEditErrorKind : uint8_t {
    Parse,
    Serialize,
    Deserialize,
    MalformedDependencies,
    MalformedSources,
    MalformedWorkspace,
    MissingDependency,
    VersionParse,
    Ambiguous,
    UnknownBoundKind,
    Io,
};

/// Исключение при разборе или редактировании `pyproject.toml`.
struct ProjectEditError : std::runtime_error {
    ProjectEditErrorKind kind{ProjectEditErrorKind::Parse};
    std::string package_name;
    std::vector<std::string> requirements;

    explicit ProjectEditError(ProjectEditErrorKind k,
                              std::string msg,
                              std::string pkg = {})
        : std::runtime_error(msg),
          kind(k),
          package_name(std::move(pkg)) {}
};

// ============================================================================
// Format-preserving TOML span-редактор (низкоуровневый движок)
// ============================================================================

/// Диапазон значения в TOML-документе (байтовые смещения [start, end)).
struct SpanRange {
    size_t start{0};
    size_t end{0};
    bool valid() const noexcept { return end > start || start == end; }
    size_t length() const noexcept { return end >= start ? end - start : 0; }
};

/// Информация о массиве в конкретной секции/ключе.
struct TomlArraySpan {
    std::string section;       // например "project" или "project.optional-dependencies"
    std::string key;           // например "dependencies" или имя extra
    bool multiline{false};
    bool on_single_line{false}; // true для inline-таблицы или ключа в одной строке
    SpanRange full_decl;       // от начала имени ключа до закрывающей ']'
    SpanRange bracket_range;   // [открывающая '[', закрывающая ']')
    std::vector<std::string> elements;
    std::vector<SpanRange> element_spans; // байтовые диапазоны тел строк (без кавычек)
    std::string quote_char;    // преобладающая кавычка: "\"" или "'"
    std::string indent;        // отступ строк внутри многострочного массива
    bool trailing_comma{false};
    std::string eol;           // "\r\n" или "\n"
};

/// Format-preserving представление TOML-документа на основе байтовых диапазонов.
class TomlSpanDoc {
public:
    TomlSpanDoc() = default;
    explicit TomlSpanDoc(std::string raw_text,
                         std::string_view eol = "\n");

    /// Исходный текст документа.
    std::string_view text() const noexcept { return text_; }

    /// Является ли основным переносом строки `\r\n`.
    bool uses_crlf() const noexcept { return eol_ == "\r\n"; }
    const std::string& eol() const noexcept { return eol_; }

    /// Найти все секции (таблицы) документа: имя секции -> диапазон строк.
    struct SectionSpan {
        std::string name;
        size_t header_start{0}; // начало строки заголовка
        size_t header_end{0};   // конец строки заголовка (включая EOL)
        size_t body_end{0};     // конец последней строки содержимого секции
    };

    /// Пересканировать текст и обновить метаданные span-ов.
    void refresh();

    /// Получить список найденных таблиц.
    const std::vector<SectionSpan>& sections() const noexcept { return sections_; }

    /// Найти секцию по точному имени (например "project", "tool.uv.sources").
    std::optional<SectionSpan> find_section(std::string_view name) const;

    /// Найти массив по (секция, ключ). Если секция пустая — ищем на верхнем уровне.
    std::optional<TomlArraySpan> find_array(std::string_view section,
                                            std::string_view key) const;

    /// Найти строковое значение `key = "..."` в секции.
    struct StringValueSpan {
        std::string value;
        SpanRange value_span;   // диапазон вместе с кавычками
        SpanRange decl_span;    // от ключа до конца значения
    };
    std::optional<StringValueSpan> find_string(std::string_view section,
                                               std::string_view key) const;

    // --- Операции мутации с сохранением форматирования ---

    /// Добавить элемент в массив (или обновить существующий по индексу).
    /// Создаёт секцию и/или ключ при отсутствии.
    ArrayEdit add_or_update_array_element(std::string_view section,
                                          std::string_view key,
                                          std::string_view element,
                                          std::optional<size_t> replace_index,
                                          bool prefer_multiline = true);

    /// Удалить элемент по индексу из массива. Возвращает true, если удалён.
    bool remove_array_element_at(std::string_view section,
                                 std::string_view key,
                                 size_t index);

    /// Установить строковое значение `key = "value"` в секции (создаёт при отсутствии).
    void set_string_value(std::string_view section,
                          std::string_view key,
                          std::string_view value);

    /// Установить сырое значение `key = <raw_val>` в секции (создаёт при отсутствии).
    void set_raw_value(std::string_view section,
                       std::string_view key,
                       std::string_view raw_value);

    /// Взять текущее полное содержимое документа.
    const std::string& raw() const noexcept { return text_; }

private:
    std::string text_;
    std::string eol_;
    std::vector<SectionSpan> sections_;

    /// Найти границы тела секции в текущем тексте.
    struct SectionBounds {
        size_t header_line_start{0};
        size_t header_line_end{0};
        size_t body_start{0};
        size_t body_end{0};
        bool exists{false};
    };
    SectionBounds locate_section(std::string_view name) const;

    /// Разобрать массив начиная с позиции объявления ключа.
    std::optional<TomlArraySpan> parse_array_at(std::string_view section,
                                                std::string_view key,
                                                size_t key_start,
                                                size_t eq_pos) const;

    /// Вставить новый элемент в существующий многострочный массив.
    void insert_into_multiline_array(const TomlArraySpan& arr,
                                     std::string_view element,
                                     std::optional<size_t> replace_index);

    /// Заменить/вставить элемент в inline-массив.
    void edit_inline_array(const TomlArraySpan& arr,
                           std::string_view element,
                           std::optional<size_t> replace_index);

    /// Создать новый массив `key = [...]` в секции.
    void create_array(std::string_view section,
                      std::string_view key,
                      std::string_view element,
                      bool multiline);

    /// Обеспечить существование секции `[section]`, вернуть её body_start/body_end.
    SectionBounds ensure_section(std::string_view section);
};

// ============================================================================
// Вспомогательные функции (нормализация, экранирование, форматирование)
// ============================================================================

/// Извлечь имя пакета из строки требования PEP 508.
std::string extract_pkg_name(std::string_view req_str);

/// Нормализовать имя пакета по PEP 503 (без исключений).
std::string normalize_pkg_name(std::string_view name);

/// Экранировать строку для TOML basic string (в двойных кавычках).
std::string escape_toml_basic_string(std::string_view s);

/// Отформатировать строку TOML с выбором кавычек (по умолчанию одинарные, как в uv).
std::string format_toml_string(std::string_view s, char preferred_quote = '\'');

// ============================================================================
// PyProjectTomlMut — редактирование pyproject.toml с сохранением формата
// ============================================================================

class PyProjectTomlMut {
public:
    explicit PyProjectTomlMut(std::string raw,
                              DependencyTarget target = DependencyTarget::PyProjectToml);

    /// Создать редактор из TOML-текста с валидацией синтаксиса через toml11.
    static PyProjectTomlMut from_toml(std::string_view raw,
                                      DependencyTarget target = DependencyTarget::PyProjectToml);

    // --- Зависимости [project].dependencies (или корень для Script) ---

    /// Добавить зависимость в `[project].dependencies`.
    /// Если `upgrade_existing == true` и пакет уже существует — заменяет его.
    /// Возвращает ArrayEdit (индекс обновлённой или добавленной записи).
    ArrayEdit add_dependency(std::string_view req_str,
                             std::string_view pkg_name = {},
                             bool upgrade_existing = true);

    /// Удалить зависимость по нормализованному имени пакета.
    /// Возвращает true, если запись была удалена.
    bool remove_dependency(std::string_view pkg_name);

    // --- Опциональные зависимости [project.optional-dependencies] ---

    ArrayEdit add_optional_dependency(std::string_view extra,
                                      std::string_view req_str,
                                      std::string_view pkg_name = {},
                                      bool upgrade_existing = true);

    bool remove_optional_dependency(std::string_view extra,
                                    std::string_view pkg_name);

    // --- Группы зависимостей PEP 735 [dependency-groups] ---

    ArrayEdit add_dependency_group_requirement(std::string_view group,
                                               std::string_view req_str,
                                               std::string_view pkg_name = {},
                                               bool upgrade_existing = true);

    bool remove_dependency_group_requirement(std::string_view group,
                                             std::string_view pkg_name);

    // --- Dev-зависимости (PEP 735 группа "dev") ---

    ArrayEdit add_dev_dependency(std::string_view req_str,
                                 std::string_view pkg_name = {},
                                 bool upgrade_existing = true);

    bool remove_dev_dependency(std::string_view pkg_name);

    // --- Источники [tool.uv.sources] ---

    /// Записать источник для пакета в `[tool.uv.sources]` как raw TOML-значение
    /// (например `{ path = "../foo", editable = true }` или `"https://..."`).
    void add_source(std::string_view pkg_name, std::string_view source_toml);

    /// Удалить источник пакета из `[tool.uv.sources]`.
    bool remove_source(std::string_view pkg_name);

    // --- Поля проекта и воркспейса ---

    void set_version(std::string_view new_version);
    void set_requires_python(std::string_view spec);
    void add_workspace_member(std::string_view member_glob);

    // --- Вывод и запись ---

    /// Получить итоговый текст TOML.
    const std::string& to_string() const noexcept { return doc_.raw(); }
    std::string_view raw() const noexcept { return doc_.raw(); }

    /// Атомарно записать в файл через yv::fs_util::write_atomic.
    void write_atomic(const std::filesystem::path& path) const;

    /// Доступ к нижележащему span-документу (для инспекции/тестов).
    const TomlSpanDoc& span_doc() const noexcept { return doc_; }

private:
    TomlSpanDoc doc_;
    DependencyTarget target_;

    /// Действие при отсутствии секции/поля для Script-цели.
    std::string project_section() const noexcept {
        return target_ == DependencyTarget::Script ? std::string{} : std::string("project");
    }
};

} // namespace yv::project_edit
