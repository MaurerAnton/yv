// yv-python-discovery: реализация ExecutableQuery и PythonDiscovery
// Паритет с upstream crates/uv-python-discovery/src/discovery.rs

#include "yv/python_discovery.hpp"

#include "yv/dirs.hpp"
#include "yv/fs.hpp"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <set>
#include <sstream>
#include <string>
#include <system_error>
#include <vector>

namespace yv::python {

namespace {

std::optional<std::string> env_nonempty(const char* name) {
    const char* v = std::getenv(name);
    if (v && *v) return std::string(v);
    return std::nullopt;
}

std::vector<std::filesystem::path> split_path_env() {
    std::vector<std::filesystem::path> dirs;
    const char* raw = std::getenv("PATH");
    if (!raw || !*raw) return dirs;
    std::string_view sv(raw);
#if defined(_WIN32)
    constexpr char sep = ';';
#else
    constexpr char sep = ':';
#endif
    std::size_t start = 0;
    while (start <= sv.size()) {
        auto pos = sv.find(sep, start);
        if (pos == std::string_view::npos) {
            if (start < sv.size()) dirs.emplace_back(std::string(sv.substr(start)));
            break;
        }
        if (pos > start) dirs.emplace_back(std::string(sv.substr(start, pos - start)));
        start = pos + 1;
    }
    return dirs;
}

// Сформировать базовые имена исполняемых файлов для поиска в PATH по запросу
std::vector<std::string> search_executable_names(const PythonRequest& req) {
    std::vector<std::string> names;
    auto push_unique = [&](std::string n) {
#if defined(_WIN32)
        if (n.size() < 4 || n.substr(n.size() - 4) != ".exe") {
            std::string win = n + ".exe";
            if (std::find(names.begin(), names.end(), win) == names.end()) {
                names.push_back(std::move(win));
            }
        }
#else
        if (std::find(names.begin(), names.end(), n) == names.end()) {
            names.push_back(std::move(n));
        }
#endif
    };

    std::optional<ImplementationName> explicit_impl;
    std::optional<VersionRequest> ver_req;

    switch (req.kind()) {
        case PythonRequest::Kind::Version:
            ver_req = req.version_request();
            break;
        case PythonRequest::Kind::Implementation:
            explicit_impl = req.implementation();
            break;
        case PythonRequest::Kind::ImplementationVersion:
            explicit_impl = req.implementation_version().first;
            ver_req = req.implementation_version().second;
            break;
        case PythonRequest::Kind::Key:
            explicit_impl = req.key().implementation;
            if (req.key().version) ver_req = *req.key().version;
            break;
        case PythonRequest::Kind::ExecutableName:
            push_unique(req.executable_name_value());
            break;
        default:
            break;
    }

    if (ver_req) {
        // Используем встроенный генератор имён из VersionRequest
        for (const auto& exe : ver_req->executable_names(explicit_impl)) {
            push_unique(exe.to_string());
        }
    }

    if (explicit_impl) {
        std::string_view base = implementation_executable_name(*explicit_impl);
        std::string b(base);
        push_unique(b + "3");
        push_unique(b);
    }

    // Базовые имена по умолчанию
    push_unique("python3");
    push_unique("python");
    push_unique("pypy3");
    push_unique("graalpy");
    return names;
}

bool env_preference_allows(const Interpreter& interp, EnvironmentPreference pref) {
    bool is_venv = interp.is_virtualenv() ||
                   interp.source == PythonSource::ActiveEnvironment ||
                   interp.source == PythonSource::DiscoveredEnvironment;
    switch (pref) {
        case EnvironmentPreference::OnlyVirtual:
            return is_venv;
        case EnvironmentPreference::OnlySystem:
            return !is_venv;
        case EnvironmentPreference::Any:
            return true;
    }
    return true;
}

bool preference_allows(PythonPreference pref, PythonSource source) {
    return preference_allows_source(pref, source);
}

} // namespace

// ============================================================================
// ExecutableQuery
// ============================================================================

ExecutableQuery ExecutableQuery::from_request(
    PythonRequest request,
    PythonPreference preference,
    PythonDownloads downloads,
    EnvironmentPreference environment_preference,
    std::optional<std::filesystem::path> managed_python_dir) {
    ExecutableQuery q;
    q.request_ = std::move(request);
    q.preference_ = preference;
    q.downloads_ = downloads;
    q.environment_preference_ = environment_preference;
    q.managed_python_dir_ = std::move(managed_python_dir);
    return q;
}

ExecutableQuery ExecutableQuery::with_environment_preference(EnvironmentPreference pref) const {
    auto copy = *this;
    copy.environment_preference_ = pref;
    return copy;
}

ExecutableQuery ExecutableQuery::with_downloads(PythonDownloads policy) const {
    auto copy = *this;
    copy.downloads_ = policy;
    return copy;
}

ExecutableQuery ExecutableQuery::with_preference(PythonPreference pref) const {
    auto copy = *this;
    copy.preference_ = pref;
    return copy;
}

ExecutableQuery ExecutableQuery::with_working_directory(const std::filesystem::path& dir) const {
    auto copy = *this;
    copy.working_directory_ = dir;
    return copy;
}

ExecutableQuery ExecutableQuery::with_virtualenv(std::optional<std::filesystem::path> venv) const {
    auto copy = *this;
    copy.virtualenv_ = std::move(venv);
    return copy;
}

ExecutableQuery ExecutableQuery::with_conda_prefix(std::optional<std::filesystem::path> prefix) const {
    auto copy = *this;
    copy.conda_prefix_ = std::move(prefix);
    return copy;
}

ExecutableQuery ExecutableQuery::with_managed_python_dir(std::optional<std::filesystem::path> dir) const {
    auto copy = *this;
    copy.managed_python_dir_ = std::move(dir);
    return copy;
}

ExecutableQuery ExecutableQuery::with_mirror(PythonInstallMirror mirror) const {
    auto copy = *this;
    copy.mirror_ = std::move(mirror);
    return copy;
}

ExecutableQuery ExecutableQuery::with_probe_cache(ProbeCache* cache) const {
    auto copy = *this;
    copy.cache_ = cache;
    return copy;
}

ExecutableQuery ExecutableQuery::with_custom_paths(std::vector<std::filesystem::path> dirs) const {
    auto copy = *this;
    copy.custom_paths_ = std::move(dirs);
    return copy;
}

ExecutableQuery ExecutableQuery::with_custom_venue(DiscoveryVenue venue) const {
    auto copy = *this;
    copy.custom_venues_.push_back(std::move(venue));
    return copy;
}

ExecutableQuery& ExecutableQuery::add_venue(DiscoveryVenue venue) {
    custom_venues_.push_back(std::move(venue));
    return *this;
}

ExecutableQuery& ExecutableQuery::add_venue(const std::filesystem::path& path, PythonSource source) {
    DiscoveryVenue v;
    v.kind = VenueKind::ProvidedPath;
    v.path = path;
    v.source = source;
    custom_venues_.push_back(std::move(v));
    return *this;
}

std::variant<DiscoveryOutcome, DiscoveryError> ExecutableQuery::perform_with_outcome() const {
    ProbeCache& cache = cache_ ? *cache_ : global_probe_cache();

    // Проверка явного файла или каталога
    if (request_.kind() == PythonRequest::Kind::File) {
        auto exe = canonicalize_executable(request_.path());
        auto res = Interpreter::query(request_.path(), PythonSource::ProvidedPath);
        if (std::holds_alternative<InterpreterError>(res)) {
            return DiscoveryError(
                DiscoveryError::Kind::PythonNotFound,
                "Failed to query Python interpreter at `" + exe.string() + "`: " +
                    std::get<InterpreterError>(res).what(),
                request_);
        }
        Interpreter interp = std::move(std::get<Interpreter>(res));
        if (!env_preference_allows(interp, environment_preference_)) {
            return DiscoveryError(
                DiscoveryError::Kind::InvalidEnvironment,
                "Interpreter at `" + exe.string() + "` does not match environment preference",
                request_);
        }
        if (!interpreter_matches_request(interp, request_)) {
            return DiscoveryError(
                DiscoveryError::Kind::NoMatchingInterpreter,
                "Interpreter at `" + exe.string() + "` does not satisfy the requested Python version",
                request_);
        }
        DiscoveryOutcome out;
        out.interpreter = std::move(interp);
        return out;
    }

    if (request_.kind() == PythonRequest::Kind::Directory) {
        auto req_dir = request_.path();
        std::filesystem::path exe_path;
        if (auto direct = find_executable_in_dir(req_dir, default_python_executable_name())) {
            exe_path = *direct;
        } else if (auto venv_exe = virtualenv_python_executable(req_dir)) {
            exe_path = *venv_exe;
        } else if (auto py3 = find_executable_in_dir(req_dir, "python3")) {
            exe_path = *py3;
        }
        if (!exe_path.empty()) {
            auto res = Interpreter::query(exe_path, PythonSource::ProvidedPath);
            if (auto* interp = std::get_if<Interpreter>(&res)) {
                if (env_preference_allows(*interp, environment_preference_) &&
                    interpreter_matches_request(*interp, request_)) {
                    DiscoveryOutcome out;
                    out.interpreter = *interp;
                    return out;
                }
            }
        }
        return DiscoveryError(
            DiscoveryError::Kind::NoMatchingInterpreter,
            "No matching Python interpreter found in directory `" + req_dir.string() + "`",
            request_);
    }

    std::set<std::string> tried_executables;
    auto try_executable = [&](const std::filesystem::path& exe,
                              PythonSource source) -> std::optional<Interpreter> {
        if (exe.empty()) return std::nullopt;
        std::error_code ec;
        if (!std::filesystem::exists(exe, ec) || ec) return std::nullopt;
        auto canon = canonicalize_executable(exe).string();
        if (!tried_executables.insert(canon).second) return std::nullopt;
        if (!preference_allows(preference_, source)) return std::nullopt;
        auto interp_opt = cache.probe(exe, source);
        if (!interp_opt) return std::nullopt;
        if (!env_preference_allows(*interp_opt, environment_preference_)) {
            return std::nullopt;
        }
        if (!interpreter_matches_request(*interp_opt, request_)) {
            return std::nullopt;
        }
        return interp_opt;
    };

    // 1. Пользовательские площадки (в порядке добавления)
    for (const auto& venue : custom_venues_) {
        if (auto found = try_executable(venue.path, venue.source)) {
            DiscoveryOutcome out;
            out.interpreter = std::move(*found);
            return out;
        }
    }

    // 2. Окружения (VIRTUAL_ENV / CONDA_PREFIX / .venv проекта)
    if (environment_preference_ != EnvironmentPreference::OnlySystem) {
        // Явно переданное виртуальное окружение
        if (virtualenv_ && !virtualenv_->empty()) {
            if (auto exe = virtualenv_python_executable(*virtualenv_)) {
                if (auto found = try_executable(*exe, PythonSource::ActiveEnvironment)) {
                    DiscoveryOutcome out;
                    out.interpreter = std::move(*found);
                    return out;
                }
            }
        }
        // Активное окружение из переменной окружения VIRTUAL_ENV
        if (auto ve = env_nonempty("VIRTUAL_ENV")) {
            if (auto exe = virtualenv_python_executable(*ve)) {
                if (auto found = try_executable(*exe, PythonSource::ActiveEnvironment)) {
                    DiscoveryOutcome out;
                    out.interpreter = std::move(*found);
                    return out;
                }
            }
        }
        // Conda prefix (явный или из CONDA_PREFIX)
        std::optional<std::filesystem::path> conda = conda_prefix_;
        if (!conda) {
            if (auto cp = env_nonempty("CONDA_PREFIX")) conda = std::filesystem::path(*cp);
        }
        if (conda && !conda->empty()) {
            for (const auto& name : {"python", "python3"}) {
                if (auto exe = find_executable_in_dir(*conda, name)) {
                    if (auto found = try_executable(*exe, PythonSource::CondaPrefix)) {
                        DiscoveryOutcome out;
                        out.interpreter = std::move(*found);
                        return out;
                    }
                }
            }
        }
        // .venv проекта из рабочей директории
        if (working_directory_) {
            if (auto venv_dir = find_project_virtualenv(*working_directory_)) {
                if (auto exe = virtualenv_python_executable(*venv_dir)) {
                    if (auto found = try_executable(*exe, PythonSource::DiscoveredEnvironment)) {
                        DiscoveryOutcome out;
                        out.interpreter = std::move(*found);
                        return out;
                    }
                }
            }
        }
    }

    // 3. Управляемые установки Python (если разрешено предпочтением)
    if (preference_allows_managed(preference_)) {
        auto installations = ManagedPythonInstallations::from_settings_or_default(managed_python_dir_);
        for (const auto& inst : installations.find_all()) {
            auto exe = inst.executable();
            if (auto found = try_executable(exe, PythonSource::Managed)) {
                DiscoveryOutcome out;
                out.interpreter = std::move(*found);
                return out;
            }
        }
    }

    // 4. Системные интерпретаторы (PATH и стандартные Unix-каталоги)
    if (preference_allows_source(preference_, PythonSource::SearchPath)) {
        auto exe_names = search_executable_names(request_);

        // Сначала кастомные каталоги (если заданы), иначе PATH
        std::vector<std::filesystem::path> search_dirs;
        if (!custom_paths_.empty()) {
            search_dirs = custom_paths_;
        } else {
            search_dirs = split_path_env();
        }

        for (const auto& dir : search_dirs) {
            for (const auto& name : exe_names) {
                if (auto exe = find_executable_in_dir(dir, name)) {
                    if (auto found = try_executable(*exe, PythonSource::SearchPath)) {
                        DiscoveryOutcome out;
                        out.interpreter = std::move(*found);
                        return out;
                    }
                }
            }
        }

        // Стандартные системные пути Unix (только если не были кастомные пути)
        if (custom_paths_.empty()) {
#if !defined(_WIN32)
            const std::vector<std::filesystem::path> sys_dirs = {
                "/usr/bin", "/usr/local/bin", "/opt/homebrew/bin", "/bin",
            };
            for (const auto& dir : sys_dirs) {
                for (const auto& name : exe_names) {
                    if (auto exe = find_executable_in_dir(dir, name)) {
                        if (auto found = try_executable(*exe, PythonSource::SearchPath)) {
                            DiscoveryOutcome out;
                            out.interpreter = std::move(*found);
                            return out;
                        }
                    }
                }
            }
#endif
        }
    }

#if defined(_WIN32)
    // 5. Реестр Windows (если поиск в PATH не дал результата)
    if (preference_allows_source(preference_, PythonSource::Registry)) {
        // На Windows поиск в реестре выполняется через стандартные установки Python из PATH/reistry;
        // при отсутствии совпадений продолжаем к автозагрузке.
    }
#endif

    // 6. Автоматическое скачивание управляемой установки (если разрешено)
    if (downloads_ == PythonDownloads::Automatic && preference_allows_managed(preference_)) {
        if (auto dl_req = PythonDownloadRequest::from_request(request_)) {
            PythonInstallMirror mirror = mirror_.value_or(PythonInstallMirror::from_env());
            auto dl_res = ManagedPythonDownload::from_request(*dl_req, mirror);
            if (auto* dl = std::get_if<ManagedPythonDownload>(&dl_res)) {
                DiscoveryOutcome out;
                out.download_required = true;
                out.download = *dl;
                return out;
            }
        }
    }

    // Не найдено: собрать подсказки (Hints)
    yv::Hints hints = yv::Hints::none();
    if (downloads_ == PythonDownloads::Manual) {
        hints.push("Use `uv python install " + request_.to_string() +
                   "` to install a compatible Python interpreter");
    } else if (environment_preference_ == EnvironmentPreference::OnlyVirtual) {
        hints.push("Create a virtual environment with `uv venv` or pass `--python` explicitly");
    } else {
        hints.push("Use `uv python install " + request_.to_string() +
                   "` to download and install a compatible Python version");
    }

    DiscoveryError::Kind kind = (request_.kind() == PythonRequest::Kind::Default ||
                                 request_.kind() == PythonRequest::Kind::Any)
        ? DiscoveryError::Kind::PythonNotFound
        : DiscoveryError::Kind::NoMatchingInterpreter;
    std::string msg = (kind == DiscoveryError::Kind::PythonNotFound)
        ? "No Python interpreter found"
        : "No Python interpreter found matching request `" + request_.to_string() + "`";

    return DiscoveryError(kind, std::move(msg), request_, std::move(hints));
}

std::variant<Interpreter, DiscoveryError> ExecutableQuery::perform() const {
    auto outcome_res = perform_with_outcome();
    if (std::holds_alternative<DiscoveryError>(outcome_res)) {
        return std::get<DiscoveryError>(outcome_res);
    }
    auto outcome = std::move(std::get<DiscoveryOutcome>(outcome_res));
    if (outcome.interpreter) {
        return std::move(*outcome.interpreter);
    }
    if (outcome.download_required && outcome.download) {
        yv::Hints hints = yv::Hints::none();
        hints.push("A managed Python installation is required: " + outcome.download->key.to_string());
        return DiscoveryError(
            DiscoveryError::Kind::DownloadRequired,
            "Python interpreter not found locally; download required for `" +
                request_.to_string() + "`",
            request_,
            std::move(hints),
            outcome.download);
    }
    return DiscoveryError(
        DiscoveryError::Kind::PythonNotFound,
        "No Python interpreter found matching `" + request_.to_string() + "`",
        request_);
}

// ============================================================================
// PythonDiscovery
// ============================================================================

PythonDiscovery PythonDiscovery::from_settings_or_default(
    PythonPreference preference,
    PythonDownloads downloads,
    EnvironmentPreference environment_preference,
    std::optional<std::filesystem::path> managed_python_dir,
    std::optional<std::filesystem::path> virtualenv,
    std::optional<std::filesystem::path> working_directory) {
    PythonDiscovery d;
    d.preference_ = preference;
    d.downloads_ = downloads;
    d.environment_preference_ = environment_preference;
    d.managed_python_dir_ = std::move(managed_python_dir);
    d.virtualenv_ = std::move(virtualenv);
    d.working_directory_ = std::move(working_directory);
    return d;
}

ExecutableQuery PythonDiscovery::query(const PythonRequest& request) const {
    auto q = ExecutableQuery::from_request(
        request, preference_, downloads_, environment_preference_, managed_python_dir_);
    if (virtualenv_) q = q.with_virtualenv(virtualenv_);
    if (conda_prefix_) q = q.with_conda_prefix(conda_prefix_);
    if (working_directory_) q = q.with_working_directory(*working_directory_);
    q = q.with_probe_cache(cache_ ? cache_ : &global_probe_cache());
    if (!custom_paths_.empty()) q = q.with_custom_paths(custom_paths_);
    return q;
}

std::variant<Interpreter, DiscoveryError> PythonDiscovery::find(
    const PythonRequest& request) const {
    return query(request).perform();
}

std::vector<Interpreter> PythonDiscovery::find_all() const {
    return find_all_matching(PythonRequest::make_any());
}

std::vector<Interpreter> PythonDiscovery::find_all_matching(
    const PythonRequest& request) const {
    std::vector<Interpreter> results;
    std::set<std::string> seen;

    ProbeCache& cache = cache_ ? *cache_ : global_probe_cache();
    auto consider = [&](const std::filesystem::path& exe, PythonSource source) {
        if (exe.empty()) return;
        std::error_code ec;
        if (!std::filesystem::exists(exe, ec) || ec) return;
        auto canon = canonicalize_executable(exe).string();
        if (!seen.insert(canon).second) return;
        if (!preference_allows(preference_, source)) return;
        auto interp_opt = cache.probe(exe, source);
        if (!interp_opt) return;
        if (!env_preference_allows(*interp_opt, environment_preference_)) return;
        if (!interpreter_matches_request(*interp_opt, request)) return;
        results.push_back(std::move(*interp_opt));
    };

    // 1. Управляемые установки
    if (preference_allows_managed(preference_)) {
        auto m = ManagedPythonInstallations::from_settings_or_default(managed_python_dir_);
        for (const auto& inst : m.find_all()) {
            consider(inst.executable(), PythonSource::Managed);
        }
    }

    // 2. Активное/проектное окружение
    if (environment_preference_ != EnvironmentPreference::OnlySystem) {
        if (virtualenv_) {
            if (auto exe = virtualenv_python_executable(*virtualenv_)) {
                consider(*exe, PythonSource::ActiveEnvironment);
            }
        }
        if (auto ve = env_nonempty("VIRTUAL_ENV")) {
            if (auto exe = virtualenv_python_executable(*ve)) {
                consider(*exe, PythonSource::ActiveEnvironment);
            }
        }
        if (working_directory_) {
            if (auto vdir = find_project_virtualenv(*working_directory_)) {
                if (auto exe = virtualenv_python_executable(*vdir)) {
                    consider(*exe, PythonSource::DiscoveredEnvironment);
                }
            }
        }
    }

    // 3. PATH и системные каталоги
    if (preference_allows_source(preference_, PythonSource::SearchPath)) {
        auto names = search_executable_names(request);
        std::vector<std::filesystem::path> dirs = custom_paths_.empty()
            ? split_path_env()
            : custom_paths_;
#if !defined(_WIN32)
        if (custom_paths_.empty()) {
            for (const char* d : {"/usr/bin", "/usr/local/bin", "/opt/homebrew/bin", "/bin"}) {
                dirs.emplace_back(d);
            }
        }
#endif
        for (const auto& dir : dirs) {
            for (const auto& name : names) {
                if (auto exe = find_executable_in_dir(dir, name)) {
                    consider(*exe, PythonSource::SearchPath);
                }
            }
        }
    }

    return results;
}

} // namespace yv::python
