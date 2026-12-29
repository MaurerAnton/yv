// Встроенный Python PEP 517/660 раннер и безопасный запуск хуков через run_subprocess.
// Без запуска через shell.

#include "yv/build_frontend/source_build.hpp"

#include "yv/unix.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <string>

namespace yv::build_frontend {

namespace fs = std::filesystem;

namespace {

constexpr const char* RESULT_MARKER = "__YV_PEP517_RESULT__:";

std::string truncate_stderr(const std::string& raw, std::size_t limit = 1024 * 1024) {
    if (raw.size() <= limit) return raw;
    return "...(truncated)...\n" + raw.substr(raw.size() - limit);
}

/// Встроенный минималистичный PEP 517 исполнитель хуков (Python 3).
/// Все параметры передаются через argv без шелл-интерполяции.
constexpr const char* PEP517_RUNNER_PY = R"PY(
import importlib, json, os, sys, traceback

def _load_backend(spec, backend_path, source_dir):
    mod_name, _, obj_path = spec.partition(":")
    src_abs = os.path.abspath(source_dir)
    if backend_path:
        bp = backend_path if os.path.isabs(backend_path) else os.path.join(src_abs, backend_path)
        bp = os.path.abspath(bp)
        sys.path.insert(0, bp)
    if src_abs not in sys.path:
        sys.path.insert(0, src_abs)
    mod = importlib.import_module(mod_name)
    obj = mod
    if obj_path:
        for part in obj_path.split("."):
            obj = getattr(obj, part)
    return obj

def _emit(payload):
    print("__YV_PEP517_RESULT__:" + json.dumps(payload))

def main():
    argv = sys.argv[1:]
    hook = argv[0]
    source_dir = argv[1]
    backend_spec = argv[2]
    backend_path = argv[3] or None
    config_settings = json.loads(argv[4]) if argv[4] else None
    metadata_dir = argv[5] or None
    out_dir = argv[6] or None

    try:
        backend = _load_backend(backend_spec, backend_path, source_dir)
        if hook == "get_requires_for_build_wheel":
            fn = getattr(backend, "get_requires_for_build_wheel", None)
            reqs = list(fn(config_settings)) if fn else []
            _emit({"ok": True, "requires": reqs})
        elif hook == "get_requires_for_build_sdist":
            fn = getattr(backend, "get_requires_for_build_sdist", None)
            reqs = list(fn(config_settings)) if fn else []
            _emit({"ok": True, "requires": reqs})
        elif hook == "get_requires_for_build_editable":
            fn = getattr(backend, "get_requires_for_build_editable", None)
            reqs = list(fn(config_settings)) if fn else []
            _emit({"ok": True, "requires": reqs})
        elif hook == "prepare_metadata_for_build_wheel":
            fn = getattr(backend, "prepare_metadata_for_build_wheel", None)
            if fn is None:
                _emit({"ok": False, "unsupported": True, "error": "Hook prepare_metadata_for_build_wheel not found"})
                return 0
            dist_info = fn(metadata_dir, config_settings)
            _emit({"ok": True, "dist_info": dist_info})
        elif hook == "prepare_metadata_for_build_editable":
            fn = getattr(backend, "prepare_metadata_for_build_editable", None)
            if fn is None:
                _emit({"ok": False, "unsupported": True, "error": "Hook prepare_metadata_for_build_editable not found"})
                return 0
            dist_info = fn(metadata_dir, config_settings)
            _emit({"ok": True, "dist_info": dist_info})
        elif hook == "build_wheel":
            fn = getattr(backend, "build_wheel")
            if metadata_dir:
                fname = fn(out_dir, config_settings, metadata_dir)
            else:
                fname = fn(out_dir, config_settings)
            _emit({"ok": True, "filename": fname})
        elif hook == "build_sdist":
            fn = getattr(backend, "build_sdist")
            fname = fn(out_dir, config_settings)
            _emit({"ok": True, "filename": fname})
        elif hook == "build_editable":
            fn = getattr(backend, "build_editable", None)
            if fn is None:
                _emit({"ok": False, "unsupported": True, "error": "Hook build_editable (PEP 660) not found"})
                return 0
            if metadata_dir:
                fname = fn(out_dir, config_settings, metadata_dir)
            else:
                fname = fn(out_dir, config_settings)
            _emit({"ok": True, "filename": fname})
        else:
            _emit({"ok": False, "error": "Unknown hook: " + hook})
            return 2
    except Exception as exc:
        tb = traceback.format_exc()
        sys.stderr.write(tb)
        sys.stderr.flush()
        _emit({"ok": False, "error": str(exc)})
        return 1
    return 0

if __name__ == "__main__":
    sys.exit(main())
)PY";

} // namespace

// ============================================================
// Вспомогательные методы SourceBuild (раннер PEP 517)
// ============================================================

std::string SourceBuild::build_pep517_runner_script() {
    return PEP517_RUNNER_PY;
}

std::string SourceBuild::build_pep517_runner_script(std::string_view /*backend_spec*/,
                                                    std::optional<std::string> /*backend_path*/) {
    // Спецификация бэкенда и backend_path передаются в argv (без подстановок в код).
    return PEP517_RUNNER_PY;
}

std::variant<std::string, BuildFrontendError> SourceBuild::run_pep517_hook(
    std::string_view hook_name,
    const std::vector<std::string>& extra_args,
    const fs::path& /*work_dir*/) {
    const std::string python_exe = python_executable_.string();
    const std::string source_str = source_dir_.string();
    const std::string backend_str = config_.build_backend;
    const std::string backend_path_str = config_.backend_path.value_or("");
    const std::string config_json = hooks_config_json();

    std::vector<std::string> argv;
    argv.reserve(8 + extra_args.size());
    argv.push_back(python_exe);
    argv.push_back("-c");
    argv.push_back(PEP517_RUNNER_PY);
    argv.push_back(std::string(hook_name));
    argv.push_back(source_str);
    argv.push_back(backend_str);
    argv.push_back(backend_path_str);
    argv.push_back(config_json);
    for (const auto& a : extra_args) {
        argv.push_back(a);
    }

    yv::unix_util::SubprocessOptions opts;
    opts.cwd = source_dir_;
    opts.capture_stdout = true;
    opts.capture_stderr = true;
    opts.timeout_ms = options_.timeout_ms;
    // Изолированная сборка не должна наследовать PYTHONPATH пользователя.
    if (!options_.no_build_isolation) {
        opts.env_remove.push_back("PYTHONPATH");
    }

    yv::unix_util::SubprocessResult res;
    try {
        res = yv::unix_util::run_subprocess(argv, opts);
    } catch (const std::exception& e) {
        return BuildFrontendError(
            BuildFrontendErrorKind::SubprocessFailed,
            std::string("Failed to launch PEP 517 hook `") + std::string(hook_name) +
                "`: " + e.what(),
            config_.build_backend, std::string(hook_name));
    }

    if (res.exec_failed) {
        return BuildFrontendError(
            BuildFrontendErrorKind::BackendNotFound,
            "Python interpreter `" + python_exe + "` could not be executed: " +
                res.error_message,
            config_.build_backend, std::string(hook_name), res.stderr_str);
    }

    // Извлекаем строку с маркером результата из stdout.
    std::string result_line;
    {
        std::size_t pos = 0;
        while (pos < res.stdout_str.size()) {
            auto nl = res.stdout_str.find('\n', pos);
            std::string_view line(res.stdout_str.data() + pos,
                                  (nl == std::string::npos ? res.stdout_str.size() : nl) - pos);
            if (line.starts_with(RESULT_MARKER)) {
                result_line = std::string(line.substr(std::char_traits<char>::length(RESULT_MARKER)));
            }
            if (nl == std::string::npos) break;
            pos = nl + 1;
        }
    }

    std::string diag_stderr = truncate_stderr(res.stderr_str, options_.max_stderr_bytes);

    if (result_line.empty()) {
        return BuildFrontendError(
            BuildFrontendErrorKind::BackendError,
            "PEP 517 hook `" + std::string(hook_name) + "` exited with code " +
                std::to_string(res.exit_code) + " without a valid result payload",
            config_.build_backend, std::string(hook_name), std::move(diag_stderr));
    }

    try {
        auto payload = nlohmann::json::parse(result_line);
        if (!payload.value("ok", false)) {
            std::string err_msg = payload.value("error", "Unknown backend error");
            auto kind = payload.value("unsupported", false)
                            ? BuildFrontendErrorKind::UnsupportedHook
                            : BuildFrontendErrorKind::BackendError;
            return BuildFrontendError(kind, err_msg, config_.build_backend,
                                      std::string(hook_name), std::move(diag_stderr));
        }
        return result_line;
    } catch (const std::exception& e) {
        return BuildFrontendError(
            BuildFrontendErrorKind::BackendError,
            std::string("Failed to parse PEP 517 hook payload: ") + e.what(),
            config_.build_backend, std::string(hook_name), std::move(diag_stderr));
    }
}

} // namespace yv::build_frontend
