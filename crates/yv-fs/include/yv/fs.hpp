#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <vector>

namespace yv::fs_util {

// Локальный алиас std::filesystem (запрещено определять в глобальной области заголовка).
namespace fs = std::filesystem;

// ============================================================
// CWD и Simplified пути (паритет с uv-fs Simplified)
// ============================================================

/// Текущая рабочая директория (кэшируется при первом обращении, аналог uv_fs::CWD).
const fs::path& current_dir();

/// Упрощение пути (удаление префикса \\?\ на Windows, no-op на Unix).
fs::path simplified(const fs::path& p);

/// Строковое представление упрощённого пути.
std::string simplified_display(const fs::path& p);

/// Канонизация пути с упрощением префикса Windows.
fs::path simple_canonicalize(const fs::path& p);

/// Пользовательский путь (относительно CWD, если возможно).
std::string user_display(const fs::path& p);

/// Пользовательский путь относительно базовой директории `base`.
std::string user_display_from(const fs::path& p, const fs::path& base);

/// Портативное представление пути (со слешами '/').
std::string portable_display(const fs::path& p);

// ============================================================
// Нормализация и относительные пути (паритет с uv-fs/src/path.rs)
// ============================================================

/// Нормализовать путь (удаление '.', свёртка '..', двойных слешей).
fs::path normalize_path(const fs::path& p);

/// Нормализовать абсолютный путь; std::nullopt, если '..' выходит за корень.
std::optional<fs::path> normalize_absolute_path(const fs::path& p);

/// Нормализовать путь и убедиться, что он строго внутри непустого `root`.
std::optional<fs::path> normalize_path_under(const fs::path& path, const fs::path& root);

/// Вычислить относительный путь от `base` к `path` (лексически, без разрешения симлинков).
std::optional<fs::path> relative_to(const fs::path& path, const fs::path& base);

/// Сделать путь абсолютным (разрешает относительно CWD без канонизации симлинков).
fs::path absolutize_path(const fs::path& p);

/// Попытаться вычислить относительный путь к `base` при `should_relativize == true`, иначе абсолютный.
fs::path try_relative_to_if(const fs::path& path, const fs::path& base, bool should_relativize);

/// Найти корень ближайшего Git-репозитория (каталог или файл `.git`), содержащего `path`.
std::optional<fs::path> find_git_repository_root(const fs::path& path);

// ============================================================
// Проверки идентичности и свойств файлов
// ============================================================

/// Проверить, ссылаются ли два пути на один файл (допускается отсутствие одного из них).
std::optional<bool> is_same_file_allow_missing(const fs::path& left, const fs::path& right);

/// Количество жёстких ссылок на файл (st_nlink).
uint64_t hardlink_count(const fs::path& path);

/// Проверить, является ли путь временным (имя начинается с ".tmp").
bool is_temporary(const fs::path& p);

/// Вернуть true, если путь указывает на базовый каталог виртуального окружения (есть pyvenv.cfg).
bool is_virtualenv_base(const fs::path& path);

/// Вернуть true, если прародительский каталог исполняемого файла — виртуальное окружение.
bool is_virtualenv_executable(const fs::path& executable);

/// Прочитать файл-редирект `.venv` (PEP 832), разрешая относительные пути от родителя.
fs::path read_venv_redirect(const fs::path& path);

// ============================================================
// LockedFile (POSIX flock с таймаутом, аналог uv-fs/src/locked_file.rs)
// ============================================================

/// Режим блокировки файла.
enum class LockedFileMode {
    Shared,
    Exclusive,
};

/// Строковое имя режима блокировки.
const char* locked_file_mode_name(LockedFileMode mode);

/// Описание ошибки блокировки файла.
struct LockedFileError : public std::runtime_error {
    enum class Kind {
        Timeout,
        Lock,
        CreateTemporary,
        PersistTemporary,
        Io,
    };

    Kind kind{Kind::Io};
    std::chrono::seconds timeout{0};
    std::string resource;
    fs::path path;
    int errno_code{0};

    LockedFileError(Kind k, std::string msg, std::string res = {}, fs::path p = {},
                    std::chrono::seconds t = std::chrono::seconds{0}, int err = 0)
        : std::runtime_error(std::move(msg))
        , kind(k)
        , timeout(t)
        , resource(std::move(res))
        , path(std::move(p))
        , errno_code(err) {}
};

/// RAII-блокировка файла через advisory flock (автоматически снимается при уничтожении).
class LockedFile {
public:
    LockedFile() = default;
    ~LockedFile();

    LockedFile(const LockedFile&) = delete;
    LockedFile& operator=(const LockedFile&) = delete;
    LockedFile(LockedFile&& other) noexcept;
    LockedFile& operator=(LockedFile&& other) noexcept;

    /// Получить блокировку на файл по пути (ожидание с таймаутом из UV_LOCK_TIMEOUT / YV_LOCK_TIMEOUT, по умолчанию 300с).
    static LockedFile acquire(const fs::path& path,
                              LockedFileMode mode,
                              const std::string& resource = "");

    /// Попытаться получить блокировку без ожидания (возвращает пустой optional при занятости).
    static std::optional<LockedFile> acquire_no_wait(const fs::path& path,
                                                     LockedFileMode mode,
                                                     const std::string& resource = "");

    /// Успешно ли захвачен файл и блокировка.
    bool is_locked() const noexcept { return fd_ >= 0; }

    /// Дескриптор файла (или -1).
    int fd() const noexcept { return fd_; }

    /// Путь заблокированного файла.
    const fs::path& path() const noexcept { return path_; }

    /// Режим блокировки.
    LockedFileMode mode() const noexcept { return mode_; }

    /// Досрочно снять блокировку и закрыть дескриптор.
    void unlock();

private:
    int fd_{-1};
    fs::path path_;
    LockedFileMode mode_{LockedFileMode::Exclusive};
};

// ============================================================
// Атомарные записи и повторы (паритет с uv-fs/src/lib.rs)
// ============================================================

/// Записать данные в файл атомарно через временный файл + rename.
void write_atomic(const fs::path& path, std::string_view data);

/// Атомарная запись с возвратом ошибки вместо исключения.
bool write_atomic_sync(const fs::path& path, std::string_view data, std::error_code* ec = nullptr);

/// Атомарная запись с сохранением симлинка и прав целевого файла.
void write_atomic_preserve(const fs::path& path, std::string_view data);

/// Атомарно записать данные, не перезаписывая существующую жесткую/символическую ссылку.
void write_new_or_replace(const fs::path& path, std::string_view data);

/// Атомарно скопировать файл через временный файл + rename.
void copy_atomic(const fs::path& from, const fs::path& to);

/// Атомарное копирование с возвратом std::error_code.
bool copy_atomic_sync(const fs::path& from, const fs::path& to, std::error_code* ec = nullptr);

/// Переименование с экспоненциальной задержкой при временных ошибках (Windows/сеть).
void rename_with_retry(const fs::path& from, const fs::path& to, int max_retries = 10);

/// Перенести временный файл в `to` с повторами при временных ошибках.
void persist_with_retry(const fs::path& from, const fs::path& to, int max_retries = 10);
bool persist_with_retry_sync(const fs::path& from, const fs::path& to, int max_retries = 10,
                             std::error_code* ec = nullptr);

/// Обёртка выполнения операции с ретраями при PermissionDenied.
bool with_retry_sync(const fs::path& from, const fs::path& to,
                     const std::string& operation_name,
                     const std::function<bool()>& operation,
                     std::error_code* ec = nullptr);

template <typename F>
inline auto with_retry(const fs::path& /*from*/, const fs::path& /*to*/, F&& op, int max_retries = 10)
    -> decltype(op()) {
    for (int i = 0; i < max_retries; ++i) {
        auto result = op();
        if (result) return result;
        if constexpr (requires { result.has_value(); }) {
            if (result.has_value()) return result;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10 * (1 << i)));
    }
    return op();
}

/// Сгенерировать уникальный путь временного файла в каталоге `dir`.
fs::path tempfile_in(const fs::path& dir);

/// RAII-обёртка временного файла в каталоге (удаляется при уничтожении, если не сохранён).
class NamedTempFile {
public:
    explicit NamedTempFile(const fs::path& dir);
    ~NamedTempFile();

    NamedTempFile(const NamedTempFile&) = delete;
    NamedTempFile& operator=(const NamedTempFile&) = delete;
    NamedTempFile(NamedTempFile&& other) noexcept;
    NamedTempFile& operator=(NamedTempFile&& other) noexcept;

    /// Путь временного файла.
    const fs::path& path() const noexcept { return path_; }

    /// Записать данные во временный файл.
    void write(std::string_view data);
    void flush();

    /// Атомарно перенести временный файл в `target`. Возвращает false при ошибке, оставляя файл для повтора.
    bool persist(const fs::path& target, std::error_code* ec = nullptr);

    /// Отказаться от автоматического удаления (передать владение пути).
    fs::path release();

private:
    fs::path path_;
    bool owned_{false};
};

// ============================================================
// Копирование, клонирование и жёсткие ссылки
// ============================================================

/// Recursively скопировать содержимое каталога `src` в `dst`.
void copy_dir_all(const fs::path& src, const fs::path& dst);

/// Клонировать файл: на Linux пытается FICLONE ioctl (reflink), затем hardlink, затем copy.
/// Возвращает true, если рефлинк удался, false при откате на hardlink/copy.
bool clone_file(const fs::path& src, const fs::path& dst);

/// Попытаться создать жёсткую ссылку, при ошибке (кросс-девайс и т.п.) скопировать файл.
void hardlink_or_copy(const fs::path& src, const fs::path& dst);

/// Создать символическую ссылку, при ошибке скопировать файл.
void symlink_or_copy(const fs::path& src, const fs::path& dst);

/// Создать символическую ссылку на Unix или скопировать файл на Windows.
void symlink_or_copy_file(const fs::path& src, const fs::path& dst);

/// Атомарно заменить символическую ссылку в `dst`, указывающую на `src`.
void replace_symlink(const fs::path& src, const fs::path& dst);

/// Создать символическую ссылку (на Unix).
void create_symlink(const fs::path& src, const fs::path& dst);

/// Удалить символическую ссылку без перехода по её цели.
void remove_symlink(const fs::path& path);

/// Прочитать цель символической ссылки.
fs::path read_link(const fs::path& p);

/// Безопасно удалить виртуальное окружение (не следует по симлинку, pyvenv.cfg удаляется последним).
void remove_virtualenv(const fs::path& location);

/// Очистить и пересоздать пустой каталог виртуального окружения. Возвращает true, если старое было удалено.
bool clear_virtualenv(const fs::path& location);

// ============================================================
// Режим линковки directory trees (паритет с uv-fs/src/link.rs)
// ============================================================

/// Режим связывания файлов.
enum class LinkMode {
    Clone,
    Copy,
    Hardlink,
    Symlink,
};

/// Поведение при существующем целевом каталоге.
enum class OnExistingDirectory {
    Fail,
    Merge,
};

/// Порядок обхода верхнеуровневого элемента.
enum class LinkOrder {
    Serial,
    Parallel,
    Deferred,
    Last,
};

/// Действие над конкретным файлом.
enum class LinkAction {
    Default,
    Copy,
};

/// Политика выбора порядка обхода и копирования файлов.
class LinkPolicy {
public:
    virtual ~LinkPolicy() = default;
    virtual LinkOrder order(const fs::path& /*name*/, bool /*is_dir*/) const { return LinkOrder::Serial; }
    virtual LinkAction action(const fs::path& /*path*/) const { return LinkAction::Default; }
};

/// Опции связывания дерева каталогов.
struct LinkOptions {
    LinkMode mode{LinkMode::Clone};
    const LinkPolicy* policy{nullptr};
    OnExistingDirectory on_existing_directory{OnExistingDirectory::Fail};

    explicit LinkOptions(LinkMode m = LinkMode::Clone) : mode(m) {}
    LinkOptions& with_policy(const LinkPolicy* p) { policy = p; return *this; }
    LinkOptions& with_on_existing_directory(OnExistingDirectory o) { on_existing_directory = o; return *this; }
};

/// Связать дерево каталогов `src` в `dst` с автоматическим фоллбэком (Clone -> Hardlink -> Copy).
/// Возвращает фактически использованный режим.
LinkMode link_dir(const fs::path& src, const fs::path& dst, const LinkOptions& options = LinkOptions{});

// ============================================================
// Безопасное удаление, права и поиск в PATH
// ============================================================

/// Рекурсивно удалить файл или каталог (обрабатывает read-only файлы и симлинки без перехода по ним).
void rm_rf(const fs::path& path);

/// Проверить, является ли путь исполняемым файлом (access X_OK + regular file / symlink).
bool is_executable(const fs::path& p);

/// Сделать файл исполняемым (добавить права +x).
void make_executable(const fs::path& p);

/// Найти исполняемый файл `cmd` в PATH (или проверить прямой путь). Возвращает nullopt если не найден.
std::optional<fs::path> which(std::string_view cmd);

/// Найти все вхождения исполняемого файла `cmd` в PATH.
std::vector<fs::path> which_all(std::string_view cmd);

/// Найти исполняемый файл в указанном списке каталогов.
std::optional<fs::path> find_executable_in_dirs(std::string_view cmd,
                                                const std::vector<fs::path>& dirs);

// ============================================================
// TempDir RAII, CACHEDIR.TAG, .gitignore и обход каталогов
// ============================================================

/// RAII-обёртка временного каталога (удаляется при уничтожении).
class TempDir {
public:
    explicit TempDir(const fs::path& prefix = "yv-tmp-");
    explicit TempDir(fs::path&& raw_path, bool own);
    ~TempDir();

    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
    TempDir(TempDir&& other) noexcept;
    TempDir& operator=(TempDir&& other) noexcept;

    const fs::path& path() const noexcept { return path_; }
    std::string str() const { return path_.string(); }
    bool valid() const noexcept { return !path_.empty(); }

private:
    fs::path path_;
    bool owned_{true};
};

/// Сигнатура CACHEDIR.TAG (по спецификации https://bford.info/cachedir/).
constexpr const char CACHEDIR_TAG_HEADER[] = "Signature: 8a477f597d28d172789f06886806bc55";

/// Проверить, содержит ли каталог валидный обычный файл CACHEDIR.TAG.
bool has_cachedir_tag(const fs::path& dir);

/// Обеспечить наличие CACHEDIR.TAG в каталоге (если отсутствует).
void ensure_cache_dir_tag(const fs::path& dir);
inline void write_cachedir_tag(const fs::path& dir) { ensure_cache_dir_tag(dir); }

/// Записать .gitignore с указанной строкой (например, "*\n") в каталог `dir`.
void write_gitignore(const fs::path& dir, std::string_view pattern = "*\n");

/// Перечислить подкаталоги каталога `dir` (пустой вектор, если каталог не существует).
std::vector<fs::path> directories(const fs::path& dir);

/// Перечислить все записи каталога `dir` (пустой вектор, если каталог не существует).
std::vector<fs::path> entries(const fs::path& dir);

/// Перечислить обычные файлы каталога `dir` (пустой вектор, если каталог не существует).
std::vector<fs::path> files(const fs::path& dir);

// ============================================================
// URL/verbatim/Python/транскодирование/пробелы (паритет с uv-fs)
// ============================================================

/// Нормализовать путь из URL (percent-decoding; на Windows обратные слеши).
std::string normalize_url_path(std::string_view path);

/// Проверить, является ли путь абсолютным Windows-путём вида C:/ или C:\.
bool is_windows_absolute_path(std::string_view path);

/// Дополнить путь Windows-префиксом \\?\ (no-op на Unix).
std::string verbatim_path(const fs::path& p);

/// Экранировать путь как Python-выражение (аналог PythonExt::escape_for_python).
std::string escape_for_python(const fs::path& p);

/// Прочитать файл с автоопределением BOM (UTF-8 / UTF-16 LE / UTF-16 BE).
std::string read_to_string_transcode(const fs::path& path);

/// Измерить физическое дисковое пространство файла (аналог physical_space).
struct PhysicalSpaceError : public std::runtime_error {
    bool unsupported{false};
    explicit PhysicalSpaceError(bool unsup, const std::string& msg)
        : std::runtime_error(msg), unsupported(unsup) {}
};

bool supports_fine_grained_accounting();
uint64_t physical_space(const fs::path& path, std::error_code* ec = nullptr);

} // namespace yv::fs_util
