#pragma once
// yv-scripts: разбор и редактирование метаданных PEP 723 inline script metadata.
// 1:1 порт upstream crates/uv-scripts (PEP 723).

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace yv::scripts {

// ============================================================================
// Типы ошибок PEP 723
// ============================================================================

/// Вид ошибки разбора или редактирования PEP 723.
enum class Pep723ErrorKind : uint8_t {
    InvalidSyntax,
    MissingMetadata,
    InvalidVersion,
    InvalidDependency,
    MultipleBlocks,
    UnclosedBlock,
    UnclosedBlockTrailingContent,
    InvalidToml,
    InvalidIndentation,
    InvalidFilename,
    IoError,
};

/// Ошибка PEP 723 (совместима со старым API: поля kind, message, line + what()).
struct Pep723Error : std::runtime_error {
    Pep723ErrorKind kind{Pep723ErrorKind::InvalidSyntax};
    std::string message;
    size_t line{0};

    Pep723Error() : std::runtime_error("") {}
    Pep723Error(Pep723ErrorKind k, std::string msg, size_t line_num = 0)
        : std::runtime_error(msg),
          kind(k),
          message(std::move(msg)),
          line(line_num) {}

    std::string to_string() const { return message; }
};

/// Результат операции PEP 723 (C++20-аналог Result<T, Pep723Error>).
template <typename T>
class Pep723Result {
public:
    Pep723Result(T val) : storage_(std::move(val)) {}
    Pep723Result(Pep723Error err) : storage_(std::move(err)) {}

    bool ok() const noexcept { return storage_.index() == 0; }
    explicit operator bool() const noexcept { return ok(); }
    bool has_value() const noexcept { return ok(); }

    T& value() & { return std::get<0>(storage_); }
    const T& value() const& { return std::get<0>(storage_); }
    T&& value() && { return std::get<0>(std::move(storage_)); }

    const Pep723Error& error() const& { return std::get<1>(storage_); }
    Pep723Error& error() & { return std::get<1>(storage_); }

private:
    std::variant<T, Pep723Error> storage_;
};

template <>
class Pep723Result<void> {
public:
    Pep723Result() : error_(std::nullopt) {}
    Pep723Result(Pep723Error err) : error_(std::move(err)) {}

    bool ok() const noexcept { return !error_.has_value(); }
    explicit operator bool() const noexcept { return ok(); }
    bool has_value() const noexcept { return ok(); }

    const Pep723Error& error() const& { return *error_; }
    Pep723Error& error() & { return *error_; }

private:
    std::optional<Pep723Error> error_;
};

// ============================================================================
// Метаданные и выделенный блок ScriptTag
// ============================================================================

/// Сырые и разобранные метаданные PEP 723.
struct Pep723Metadata {
    // --- Совместимые поля старого API ---
    std::vector<std::string> dependencies;
    std::string python_version;
    std::string script_content;
    bool is_pep723{false};

    // --- Полные поля апстрим uv 0.14.0 / PEP 723 ---
    std::optional<std::string> requires_python;
    std::string raw;           // исходный TOML-блок без префиксов '# '
    std::string tool_uv_raw;   // сырой TOML подтаблицы [tool.uv]
    std::optional<std::string> exclude_newer;
    std::vector<std::string> index_urls;
    std::string sources_raw;   // сырой TOML таблицы [tool.uv.sources]
};

/// Выделенный из скрипта блок `# /// script ... # ///`.
struct ScriptTag {
    std::string prelude;   // содержимое скрипта до блока (включая shebang)
    std::string metadata;  // TOML-метаданные без префиксов комментариев
    std::string postlude;  // содержимое скрипта после закрывающего `# ///`

    /// Строгий разбор блока PEP 723 из содержимого скрипта.
    /// Возвращает nullopt, если блока `# /// script` нет.
    static Pep723Result<std::optional<ScriptTag>> parse(std::string_view contents);
};

// ============================================================================
// Вспомогательные функции PEP 723
// ============================================================================

/// Преобразовать TOML-текст метаданных в блок комментариев PEP 723:
/// `# /// script\n# ...\n# ///\n`.
std::string serialize_metadata(std::string_view metadata_toml);

/// Извлечь имя пакета из PEP 508 строки зависимости (до операторов версии/extras/markers).
std::string extract_requirement_name(std::string_view req_str);

// ============================================================================
// Pep723Script — основной класс скрипта PEP 723
// ============================================================================

class Pep723Script {
public:
    std::filesystem::path path;
    Pep723Metadata metadata;
    std::string prelude;
    std::string postlude;

    Pep723Script() = default;
    Pep723Script(std::filesystem::path p,
                 Pep723Metadata meta,
                 std::string pre,
                 std::string post);

    // --- Совместимый статический API ---

    /// Совместимый парсер: возвращает nullopt, если блок отсутствует или невалиден.
    static std::optional<Pep723Metadata> parse(const std::string& content);
    static std::optional<Pep723Metadata> parse_file(const std::filesystem::path& path);
    static bool is_pep723(const std::string& content);

    // --- Строгий апстрим API ---

    /// Строгий разбор PEP 723 из байтов (возвращает ошибку при нарушении спецификации).
    static Pep723Result<std::optional<Pep723Metadata>> parse_strict(std::string_view contents);

    /// Прочитать скрипт PEP 723 с диска.
    /// Возвращает nullopt, если в файле нет блока `# /// script`.
    static Pep723Result<std::optional<Pep723Script>> from_path(
        const std::filesystem::path& path);

    /// Разобрать скрипт PEP 723 из буфера с указанием пути.
    static Pep723Result<std::optional<Pep723Script>> from_contents(
        const std::filesystem::path& path,
        std::string_view contents);

    /// Создать новый PEP 723 скрипт на диске (аналог upstream Pep723Script::create).
    static Pep723Result<void> create(
        const std::filesystem::path& path,
        std::string_view requires_python = {},
        std::optional<std::string_view> existing_contents = std::nullopt,
        bool bare = false);

    // --- Сериализация и запись ---

    /// Собрать полное содержимое скрипта с заданным TOML-блоком метаданных.
    std::string to_string(std::string_view metadata_toml) const;

    /// Собрать полное содержимое скрипта из текущего metadata.raw.
    std::string to_string() const;

    /// Записать скрипт с новым TOML-блоком на диск (с сохранением prelude/postlude).
    Pep723Result<void> write(std::string_view metadata_toml) const;

    /// Записать текущее состояние скрипта на диск.
    Pep723Result<void> write() const;

    // --- Операции редактирования метаданных ---

    /// Добавить зависимость (PEP 508) в массив `dependencies`.
    Pep723Result<void> add_dependency(std::string_view req_str);

    /// Удалить зависимость по имени пакета (с нормализацией PEP 503).
    Pep723Result<bool> remove_dependency(std::string_view pkg_name);

    /// Установить `requires-python`.
    Pep723Result<void> set_requires_python(std::string_view spec);

    /// Обновить сырой TOML-блок метаданных через пользовательскую функцию и записать файл.
    Pep723Result<void> update_metadata(
        const std::function<void(std::string& raw_toml)>& mutator);

    /// Обновить структуру Pep723Metadata через пользовательскую функцию и записать файл.
    Pep723Result<void> update_metadata_struct(
        const std::function<void(Pep723Metadata&)>& mutator);

    /// Проверить, пустая ли метатаблица или содержит ли только пустой список зависимостей.
    bool has_empty_metadata() const noexcept;
};

} // namespace yv::scripts
