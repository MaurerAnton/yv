// yv-python-managed: реестр управляемых установок (ManagedPythonInstallations / ManagedPythonInstallation)
// Паритет с upstream crates/uv-python-managed/src/managed.rs

#include "yv/python_managed.hpp"

#include "yv/dirs.hpp"
#include "yv/fs.hpp"
#include "yv/state.hpp"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <system_error>
#include <vector>

namespace yv::python {

namespace {

// Имя файла-маркера завершённой установки (паритет с upstream INSTALLATION_COMPLETE)
constexpr const char* kInstallationCompleteMarker = "INSTALLATION_COMPLETE";

// Имя файла блокировки каталога установки
constexpr const char* kInstallationLockFile = ".lock";

// Имя бинарника Python в дистрибутиве python-build-standalone
std::string managed_executable_full_name(const PythonInstallationKey& key) {
#if defined(_WIN32)
    return std::string(key.executable_name_minor()) + ".exe";
#else
    return key.executable_name_minor();
#endif
}

// Проверить, является ли путь существующим исполняемым файлом
bool path_is_executable(const std::filesystem::path& p) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(p, ec) || ec) return false;
#if !defined(_WIN32)
    auto perms = std::filesystem::status(p, ec).permissions();
    if (ec) return false;
    return (perms & std::filesystem::perms::owner_exec) != std::filesystem::perms::none ||
           (perms & std::filesystem::perms::group_exec) != std::filesystem::perms::none ||
           (perms & std::filesystem::perms::others_exec) != std::filesystem::perms::none;
#else
    return true;
#endif
}

// Реализация по умолчанию для запроса PythonVersion -> implementation_name
ImplementationName impl_or_cpython(const PythonInstallationKey& key) {
    if (key.implementation.is_known()) {
        return key.implementation.known_value();
    }
    return ImplementationName::CPython;
}

} // namespace

// ============================================================================
// ManagedPythonInstallation
// ============================================================================

ManagedPythonInstallation::ManagedPythonInstallation(
    PythonInstallationKey key,
    std::filesystem::path root)
    : key_(std::move(key))
    , root_(std::move(root)) {}

std::filesystem::path ManagedPythonInstallation::executable() const {
    auto exe_name = managed_executable_full_name(key_);
    std::filesystem::path bin_dir;
    if (key_.os().kind == platform::OsKind::Windows) {
        // Стандартный python-build-standalone на Windows использует корневой каталог (python.exe)
        bin_dir = root_;
        if (auto p = root_ / "Scripts" / exe_name; path_is_executable(p)) {
            return p;
        }
        if (auto p = root_ / exe_name; path_is_executable(p)) {
            return p;
        }
    }
    bin_dir = root_ / "bin";
    if (auto p = bin_dir / exe_name; path_is_executable(p)) {
        return p;
    }
    if (auto p = bin_dir / key_.executable_name_major(); path_is_executable(p)) {
        return p;
    }
    if (auto p = bin_dir / key_.executable_name(); path_is_executable(p)) {
        return p;
    }
    return bin_dir / exe_name;
}

std::filesystem::path ManagedPythonInstallation::executable_minor() const {
    std::filesystem::path dir = (key_.os().kind == platform::OsKind::Windows) ? root_ : (root_ / "bin");
    return dir / managed_executable_full_name(key_);
}

std::filesystem::path ManagedPythonInstallation::executable_default() const {
    std::filesystem::path dir = (key_.os().kind == platform::OsKind::Windows) ? root_ : (root_ / "bin");
    std::string name = key_.executable_name();
#if defined(_WIN32)
    if (name.size() < 4 || name.substr(name.size() - 4) != ".exe") {
        name += ".exe";
    }
#endif
    return dir / name;
}

std::filesystem::path ManagedPythonInstallation::complete_marker() const {
    return root_ / kInstallationCompleteMarker;
}

bool ManagedPythonInstallation::is_complete() const {
    std::error_code ec;
    return std::filesystem::is_regular_file(complete_marker(), ec) && !ec;
}

bool ManagedPythonInstallation::is_valid() const {
    std::error_code ec;
    if (!std::filesystem::is_directory(root_, ec) || ec) return false;
    if (!is_complete()) return false;
    return path_is_executable(executable());
}

bool ManagedPythonInstallation::ensure_executable() const {
    auto exe = executable();
    if (path_is_executable(exe)) {
        return true;
    }
    auto minor_exe = executable_minor();
    if (!path_is_executable(minor_exe)) {
        return false;
    }
    // Восстановить симлинк bin/python -> bin/python3.X при отсутствии
    auto def_exe = executable_default();
    std::error_code ec;
    std::filesystem::remove(def_exe, ec);
    ec.clear();
    std::filesystem::create_symlink(minor_exe.filename(), def_exe, ec);
    return !ec || path_is_executable(def_exe);
}

void ManagedPythonInstallation::mark_complete() const {
    std::error_code ec;
    std::filesystem::create_directories(root_, ec);
    std::ofstream out(complete_marker(), std::ios::binary | std::ios::trunc);
    if (out) {
        out << "1\n";
    }
}

bool ManagedPythonInstallation::same_interpreter(const Interpreter& interp) const {
    if (interp.source != PythonSource::Managed) return false;
    // Сравнить корень установки с sys_prefix / файлом интерпретатора
    std::error_code ec;
    auto canon_root = std::filesystem::weakly_canonical(root_, ec);
    if (ec) canon_root = root_;
    auto canon_prefix = std::filesystem::weakly_canonical(interp.sys_prefix, ec);
    if (ec) canon_prefix = interp.sys_prefix;
    if (!canon_root.empty() && !canon_prefix.empty() && canon_root == canon_prefix) {
        return true;
    }
    auto canon_exe = canonicalize_executable(interp.sys_executable);
    auto my_exe = canonicalize_executable(executable());
    return !my_exe.empty() && canon_exe == my_exe;
}

// ============================================================================
// ManagedPythonInstallations
// ============================================================================

ManagedPythonInstallations::ManagedPythonInstallations(std::filesystem::path root)
    : root_(std::move(root)) {}

ManagedPythonInstallations ManagedPythonInstallations::from_settings_or_default(
    std::optional<std::filesystem::path> python_install_dir) {
    if (python_install_dir && !python_install_dir->empty()) {
        return ManagedPythonInstallations(*python_install_dir);
    }
    // Проверка переменной окружения UV_PYTHON_INSTALL_DIR / YV_PYTHON_INSTALL_DIR
    if (const char* env = std::getenv("UV_PYTHON_INSTALL_DIR"); env && *env) {
        return ManagedPythonInstallations(std::filesystem::path(env));
    }
    if (const char* env = std::getenv("YV_PYTHON_INSTALL_DIR"); env && *env) {
        return ManagedPythonInstallations(std::filesystem::path(env));
    }
    // Использовать yv::dirs::user_python_dir() или yv::state::data_dir()/python
    if (auto dir = yv::dirs::user_python_dir(); dir && !dir->empty()) {
        return ManagedPythonInstallations(*dir);
    }
    return ManagedPythonInstallations(yv::state::data_dir() / "python");
}

std::vector<ManagedPythonInstallation> ManagedPythonInstallations::find_all() const {
    std::vector<ManagedPythonInstallation> installations;
    std::error_code ec;
    if (!std::filesystem::is_directory(root_, ec) || ec) {
        return installations;
    }

    for (const auto& entry : std::filesystem::directory_iterator(root_, ec)) {
        if (ec) break;
        if (!entry.is_directory(ec) || ec) continue;
        auto name = entry.path().filename().string();
        auto parsed = PythonInstallationKey::parse(name);
        if (!std::holds_alternative<PythonInstallationKey>(parsed)) {
            continue;
        }
        ManagedPythonInstallation inst(
            std::get<PythonInstallationKey>(parsed),
            entry.path());
        if (inst.is_valid()) {
            installations.push_back(std::move(inst));
        }
    }

    // Стабильная сортировка по ключу установки (от младших к старшим / детерминированно)
    std::sort(installations.begin(), installations.end(),
              [](const ManagedPythonInstallation& a, const ManagedPythonInstallation& b) {
                  return a.key() < b.key();
              });

    return installations;
}

std::vector<ManagedPythonInstallation> ManagedPythonInstallations::find_version(
    const VersionRequest& version,
    std::optional<ImplementationName> implementation) const {
    std::vector<ManagedPythonInstallation> matched;
    for (const auto& inst : find_all()) {
        if (implementation) {
            auto impl = impl_or_cpython(inst.key());
            if (impl != *implementation) continue;
        }
        if (!version.matches_version(inst.version())) continue;
        matched.push_back(inst);
    }
    // Отсортировать по убыванию версии (наиболее новые сначала — паритет с uv)
    std::sort(matched.begin(), matched.end(),
              [](const ManagedPythonInstallation& a, const ManagedPythonInstallation& b) {
                  if (a.key() != b.key()) return a.key() > b.key();
                  return false;
              });
    return matched;
}

std::optional<ManagedPythonInstallation> ManagedPythonInstallations::find_key(
    const PythonInstallationKey& key) const {
    auto dir = root_ / key.to_string();
    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec) || ec) {
        return std::nullopt;
    }
    ManagedPythonInstallation inst(key, dir);
    if (!inst.is_valid()) {
        return std::nullopt;
    }
    return inst;
}

std::variant<ManagedPythonInstallation, ManagedPythonError>
ManagedPythonInstallations::create_installation_directory(
    const PythonInstallationKey& key) const {
    auto dir = root_ / key.to_string();
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (ec) {
        return ManagedPythonError(
            ManagedPythonError::Kind::Io,
            "Failed to create installation directory `" + dir.string() + "`: " + ec.message());
    }
    return ManagedPythonInstallation(key, dir);
}

std::variant<ManagedPythonInstallation, ManagedPythonError>
ManagedPythonInstallations::add(const std::filesystem::path& installation_dir) const {
    std::error_code ec;
    if (!std::filesystem::is_directory(installation_dir, ec) || ec) {
        return ManagedPythonError(
            ManagedPythonError::Kind::NotFound,
            "Installation directory does not exist: " + installation_dir.string());
    }
    auto name = installation_dir.filename().string();
    auto parsed = PythonInstallationKey::parse(name);
    if (std::holds_alternative<PythonInstallationKeyError>(parsed)) {
        return ManagedPythonError(
            ManagedPythonError::Kind::ParseKey,
            std::get<PythonInstallationKeyError>(parsed).what());
    }
    PythonInstallationKey key = std::get<PythonInstallationKey>(parsed);
    ManagedPythonInstallation inst(std::move(key), installation_dir);
    if (!inst.is_valid()) {
        return ManagedPythonError(
            ManagedPythonError::Kind::InvalidInstallation,
            "Python installation at `" + installation_dir.string() + "` is incomplete or invalid");
    }
    return inst;
}

bool ManagedPythonInstallations::remove(const ManagedPythonInstallation& installation) const {
    std::error_code ec;
    if (!std::filesystem::exists(installation.root(), ec) || ec) {
        return false;
    }
    // Эксклюзивная блокировка .lock перед удалением
    {
        auto lock_path = installation.root() / kInstallationLockFile;
        auto lock = yv::fs_util::LockedFile::acquire_no_wait(
            lock_path, yv::fs_util::LockedFileMode::Exclusive, "managed-python");
        std::filesystem::remove_all(installation.root(), ec);
    }
    return !ec;
}

std::optional<std::filesystem::path> ManagedPythonInstallations::executable_dir() {
    return yv::dirs::user_executable_directory();
}

bool ManagedPythonInstallations::create_link_to_executable(
    const std::filesystem::path& link_dir,
    const std::filesystem::path& executable,
    const std::string& name) {
    std::error_code ec;
    std::filesystem::create_directories(link_dir, ec);
    if (ec) return false;
    auto link_path = link_dir / name;
#if defined(_WIN32)
    if (name.size() < 4 || name.substr(name.size() - 4) != ".exe") {
        link_path += ".exe";
    }
    std::filesystem::remove(link_path, ec);
    ec.clear();
    std::filesystem::copy_file(executable, link_path,
                               std::filesystem::copy_options::overwrite_existing, ec);
    return !ec;
#else
    std::filesystem::remove(link_path, ec);
    ec.clear();
    std::filesystem::create_symlink(executable, link_path, ec);
    return !ec;
#endif
}

} // namespace yv::python
