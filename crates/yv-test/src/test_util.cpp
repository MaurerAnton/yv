#include "yv/test_util.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <utility>
#include <unistd.h>

#include "yv/unix.hpp"

namespace yv::test_util {

// ============================================================
// Вспомогательные функции
// ============================================================

std::uint64_t next_unique_id() {
    static std::atomic<std::uint64_t> counter{0};
    const auto tick = static_cast<std::uint64_t>(
        std::chrono::steady_clock::now().time_since_epoch().count());
    const auto seq = counter.fetch_add(1, std::memory_order_relaxed);
    const auto pid = static_cast<std::uint64_t>(::getpid());
    return (pid * 1000003ULL) ^ (seq * 2654435761ULL) ^ tick;
}

std::string normalize_pypi_path(std::string_view name) {
    std::string out;
    out.reserve(name.size());
    bool prev_sep = false;
    for (unsigned char c : name) {
        if (c == '-' || c == '_' || c == '.') {
            if (!prev_sep) {
                out.push_back('-');
                prev_sep = true;
            }
        } else {
            out.push_back(static_cast<char>(std::tolower(c)));
            prev_sep = false;
        }
    }
    return out;
}

std::string redact_url_credentials(std::string_view url) {
    const auto scheme_pos = url.find("://");
    if (scheme_pos == std::string_view::npos) {
        return std::string(url);
    }
    const std::size_t auth_start = scheme_pos + 3;
    const std::size_t auth_end = url.find_first_of("/?#", auth_start);
    const std::string_view authority =
        url.substr(auth_start, auth_end == std::string_view::npos ? std::string_view::npos
                                                                  : auth_end - auth_start);
    const auto at_pos = authority.rfind('@');
    if (at_pos == std::string_view::npos) {
        return std::string(url);
    }
    std::string out;
    out.reserve(url.size());
    out.append(url.substr(0, auth_start));
    out.append("<redacted>");
    out.append(url.substr(auth_start + at_pos));
    return out;
}

namespace {

void replace_all(std::string& text, std::string_view from, std::string_view to) {
    if (from.empty()) {
        return;
    }
    std::size_t pos = 0;
    while ((pos = text.find(from, pos)) != std::string::npos) {
        text.replace(pos, from.size(), to);
        pos += to.size();
    }
}

std::string strip_ansi_sequences(std::string_view input) {
    std::string out;
    out.reserve(input.size());
    std::size_t i = 0;
    while (i < input.size()) {
        if (input[i] == '\x1b' && i + 1 < input.size()) {
            const char next = input[i + 1];
            if (next == '[') {
                // CSI: ESC [ параметры промежуточные финальный-байт (0x40..0x7E)
                i += 2;
                while (i < input.size()) {
                    const unsigned char c = static_cast<unsigned char>(input[i++]);
                    if (c >= 0x40 && c <= 0x7E) {
                        break;
                    }
                }
                continue;
            }
            if (next == ']') {
                // OSC: ESC ] ... (BEL или ESC \)
                i += 2;
                while (i < input.size()) {
                    if (input[i] == '\x07') {
                        ++i;
                        break;
                    }
                    if (input[i] == '\x1b' && i + 1 < input.size() && input[i + 1] == '\\') {
                        i += 2;
                        break;
                    }
                    ++i;
                }
                continue;
            }
        }
        out.push_back(input[i++]);
    }
    return out;
}

std::string format_env_value(std::string value) {
    return value;
}

} // namespace

std::string normalize_output(std::string_view text) {
    NormalizeOptions opts;
    return normalize_output(text, opts);
}

std::string normalize_output(std::string_view text, const NormalizeOptions& opts) {
    std::string result = opts.strip_ansi ? strip_ansi_sequences(text) : std::string(text);

    // Приводим переводы строк к LF.
    std::string lf;
    lf.reserve(result.size());
    for (std::size_t i = 0; i < result.size(); ++i) {
        if (result[i] == '\r' && i + 1 < result.size() && result[i + 1] == '\n') {
            continue;
        }
        if (result[i] == '\r') {
            lf.push_back('\n');
        } else {
            lf.push_back(result[i]);
        }
    }
    result = std::move(lf);

    // Заменяем пути в порядке от самых длинных (дочерние каталоги) к корню.
    auto replace_path = [&result](const std::filesystem::path& p, std::string_view marker) {
        if (p.empty()) {
            return;
        }
        const std::string raw = p.string();
        if (!raw.empty() && raw != "/") {
            replace_all(result, raw, marker);
        }
        std::error_code ec;
        const auto canonical = std::filesystem::weakly_canonical(p, ec);
        if (!ec && !canonical.empty()) {
            const std::string canon_str = canonical.string();
            if (canon_str != raw && canon_str != "/") {
                replace_all(result, canon_str, marker);
            }
        }
    };

    replace_path(opts.cache_dir, "<CACHE>");
    replace_path(opts.venv_dir, "<VENV>");
    replace_path(opts.home_dir, "<HOME>");
    replace_path(opts.root_dir, "<ROOT>");

    if (opts.trim_trailing_spaces) {
        std::string trimmed;
        trimmed.reserve(result.size());
        std::size_t i = 0;
        while (i < result.size()) {
            const std::size_t nl = result.find('\n', i);
            const std::size_t line_end = (nl == std::string::npos) ? result.size() : nl;
            std::size_t end = line_end;
            while (end > i && (result[end - 1] == ' ' || result[end - 1] == '\t')) {
                --end;
            }
            trimmed.append(result, i, end - i);
            if (nl != std::string::npos) {
                trimmed.push_back('\n');
                i = nl + 1;
            } else {
                break;
            }
        }
        result = std::move(trimmed);
    }

    if (opts.ensure_trailing_newline && !result.empty() && result.back() != '\n') {
        result.push_back('\n');
    }

    return result;
}

// ============================================================
// Реализация утверждений
// ============================================================

namespace detail {

std::string format_location(const std::source_location& loc) {
    std::ostringstream oss;
    oss << loc.file_name() << ":" << loc.line();
    return oss.str();
}

} // namespace detail

void assert_true(bool condition, std::string_view message, const std::source_location& loc) {
    if (!condition) {
        std::ostringstream oss;
        oss << "assertion failed at " << detail::format_location(loc);
        if (!message.empty()) {
            oss << ": " << message;
        }
        throw AssertionError(oss.str());
    }
}

void assert_false(bool condition, std::string_view message, const std::source_location& loc) {
    if (condition) {
        std::ostringstream oss;
        oss << "assertion failed at " << detail::format_location(loc);
        if (!message.empty()) {
            oss << ": " << message;
        } else {
            oss << ": expected false, got true";
        }
        throw AssertionError(oss.str());
    }
}

void assert_contains(std::string_view haystack, std::string_view needle,
                     std::string_view context, const std::source_location& loc) {
    if (haystack.find(needle) == std::string_view::npos) {
        std::ostringstream oss;
        oss << "assertion failed at " << detail::format_location(loc);
        if (!context.empty()) {
            oss << " [" << context << "]";
        }
        oss << ": expected output to contain `" << needle << "`\nactual output:\n"
            << haystack;
        throw AssertionError(oss.str());
    }
}

void assert_not_contains(std::string_view haystack, std::string_view needle,
                         std::string_view context, const std::source_location& loc) {
    if (haystack.find(needle) != std::string_view::npos) {
        std::ostringstream oss;
        oss << "assertion failed at " << detail::format_location(loc);
        if (!context.empty()) {
            oss << " [" << context << "]";
        }
        oss << ": expected output NOT to contain `" << needle << "`\nactual output:\n"
            << haystack;
        throw AssertionError(oss.str());
    }
}

void assert_eq(std::string_view actual, std::string_view expected, std::string_view context,
               const std::source_location& loc) {
    if (actual != expected) {
        std::ostringstream oss;
        oss << "assertion failed at " << detail::format_location(loc);
        if (!context.empty()) {
            oss << " [" << context << "]";
        }
        oss << ": expected `" << expected << "`, got `" << actual << "`";
        throw AssertionError(oss.str());
    }
}

void assert_ne(std::string_view actual, std::string_view not_expected, std::string_view context,
               const std::source_location& loc) {
    if (actual == not_expected) {
        std::ostringstream oss;
        oss << "assertion failed at " << detail::format_location(loc);
        if (!context.empty()) {
            oss << " [" << context << "]";
        }
        oss << ": value must not equal `" << actual << "`";
        throw AssertionError(oss.str());
    }
}

// ============================================================
// TempWorkspace
// ============================================================

TempWorkspace::TempWorkspace(std::string prefix, Retention retention)
    : retention_(retention) {
    if (prefix.empty()) {
        prefix = "yv-test-";
    }
    std::error_code ec;
    std::filesystem::path base = std::filesystem::temp_directory_path(ec);
    if (ec || base.empty()) {
        base = "/tmp";
    }
    const std::string dir_name =
        prefix + std::to_string(::getpid()) + "-" + std::to_string(next_unique_id());
    root_ = base / dir_name;

    // Повторяем попытку с суффиксом при крайне маловероятном совпадении.
    for (int attempt = 0; attempt < 5; ++attempt) {
        if (std::filesystem::create_directories(root_, ec)) {
            owns_dir_ = true;
            return;
        }
        if (!ec) {
            // Директория уже существовала — пробуем другое имя.
            owns_dir_ = false;
        }
        root_ = base / (dir_name + "-" + std::to_string(attempt + 1));
        ec.clear();
    }
    // Если не удалось создать — оставляем путь, вызовы файловых методов вернут ошибки.
    owns_dir_ = false;
}

TempWorkspace::~TempWorkspace() {
    cleanup();
}

TempWorkspace::TempWorkspace(TempWorkspace&& other) noexcept
    : root_(std::move(other.root_)),
      retention_(other.retention_),
      failed_(other.failed_),
      owns_dir_(other.owns_dir_) {
    other.owns_dir_ = false;
}

TempWorkspace& TempWorkspace::operator=(TempWorkspace&& other) noexcept {
    if (this != &other) {
        cleanup();
        root_ = std::move(other.root_);
        retention_ = other.retention_;
        failed_ = other.failed_;
        owns_dir_ = other.owns_dir_;
        other.owns_dir_ = false;
    }
    return *this;
}

void TempWorkspace::cleanup() noexcept {
    if (!owns_dir_ || root_.empty()) {
        return;
    }
    const bool should_remove = (retention_ == Retention::Cleanup) ||
                               (retention_ == Retention::RetainOnFailure && !failed_);
    if (should_remove) {
        std::error_code ec;
        std::filesystem::remove_all(root_, ec);
    }
    owns_dir_ = false;
}

std::filesystem::path TempWorkspace::path(const std::filesystem::path& rel) const {
    if (rel.is_absolute()) {
        return rel;
    }
    if (rel.empty() || rel == ".") {
        return root_;
    }
    return root_ / rel;
}

std::filesystem::path TempWorkspace::cache_dir() const {
    auto p = root_ / "cache";
    std::error_code ec;
    std::filesystem::create_directories(p, ec);
    return p;
}

std::filesystem::path TempWorkspace::venv_dir() const {
    auto p = root_ / "venv";
    std::error_code ec;
    std::filesystem::create_directories(p, ec);
    return p;
}

std::filesystem::path TempWorkspace::home_dir() const {
    auto p = root_ / "home";
    std::error_code ec;
    std::filesystem::create_directories(p, ec);
    return p;
}

std::filesystem::path TempWorkspace::workspace_dir() const {
    auto p = root_ / "workspace";
    std::error_code ec;
    std::filesystem::create_directories(p, ec);
    return p;
}

std::filesystem::path TempWorkspace::bin_dir() const {
    auto p = root_ / "bin";
    std::error_code ec;
    std::filesystem::create_directories(p, ec);
    return p;
}

std::filesystem::path TempWorkspace::python_dir() const {
    auto p = root_ / "python";
    std::error_code ec;
    std::filesystem::create_directories(p, ec);
    return p;
}

std::filesystem::path TempWorkspace::state_dir() const {
    auto p = root_ / "state";
    std::error_code ec;
    std::filesystem::create_directories(p, ec);
    return p;
}

std::filesystem::path TempWorkspace::archive_dir() const {
    auto p = root_ / "archive";
    std::error_code ec;
    std::filesystem::create_directories(p, ec);
    return p;
}

std::filesystem::path TempWorkspace::write_file(const std::filesystem::path& rel,
                                                std::string_view content) {
    const auto full = path(rel);
    if (!full.parent_path().empty()) {
        std::error_code ec;
        std::filesystem::create_directories(full.parent_path(), ec);
    }
    std::ofstream ofs(full, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        throw std::runtime_error("TempWorkspace: cannot write file " + full.string());
    }
    if (!content.empty()) {
        ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
    }
    if (!ofs) {
        throw std::runtime_error("TempWorkspace: write failed for " + full.string());
    }
    return full;
}

std::filesystem::path TempWorkspace::write_bytes(const std::filesystem::path& rel,
                                                 const std::vector<std::uint8_t>& bytes) {
    return write_file(rel, std::string_view(reinterpret_cast<const char*>(bytes.data()),
                                            bytes.size()));
}

std::string TempWorkspace::read_file(const std::filesystem::path& rel) const {
    const auto full = path(rel);
    std::ifstream ifs(full, std::ios::binary);
    if (!ifs) {
        throw std::runtime_error("TempWorkspace: cannot read file " + full.string());
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return oss.str();
}

std::vector<std::uint8_t> TempWorkspace::read_bytes(const std::filesystem::path& rel) const {
    const std::string data = read_file(rel);
    return std::vector<std::uint8_t>(data.begin(), data.end());
}

bool TempWorkspace::exists(const std::filesystem::path& rel) const {
    std::error_code ec;
    return std::filesystem::exists(path(rel), ec);
}

bool TempWorkspace::is_dir(const std::filesystem::path& rel) const {
    std::error_code ec;
    return std::filesystem::is_directory(path(rel), ec);
}

void TempWorkspace::make_dir(const std::filesystem::path& rel) const {
    std::error_code ec;
    std::filesystem::create_directories(path(rel), ec);
}

bool TempWorkspace::remove(const std::filesystem::path& rel) const {
    std::error_code ec;
    return std::filesystem::remove_all(path(rel), ec) > 0;
}

std::filesystem::path TempWorkspace::make_pyproject(const std::string& name,
                                                    const std::string& version,
                                                    const std::vector<std::string>& deps,
                                                    const std::vector<std::string>& dev_deps,
                                                    const std::string& requires_python,
                                                    const std::filesystem::path& rel) {
    std::ostringstream toml;
    toml << "[project]\n";
    toml << "name = \"" << name << "\"\n";
    toml << "version = \"" << version << "\"\n";
    if (!requires_python.empty()) {
        toml << "requires-python = \"" << requires_python << "\"\n";
    }
    toml << "dependencies = [\n";
    for (const auto& d : deps) {
        toml << "    \"" << d << "\",\n";
    }
    toml << "]\n";

    if (!dev_deps.empty()) {
        toml << "\n[dependency-groups]\n";
        toml << "dev = [\n";
        for (const auto& d : dev_deps) {
            toml << "    \"" << d << "\",\n";
        }
        toml << "]\n";
    }

    // Если вызывающий передал путь к каталогу — дописываем pyproject.toml.
    std::filesystem::path target = rel;
    if (rel == "." || rel.filename() != "pyproject.toml") {
        target = rel / "pyproject.toml";
    }
    return write_file(target, toml.str());
}

std::filesystem::path TempWorkspace::make_package(const std::string& name,
                                                  const std::string& version,
                                                  const std::vector<std::string>& deps,
                                                  const std::vector<std::string>& dev_deps,
                                                  const std::string& requires_python,
                                                  const std::filesystem::path& rel_dir) {
    auto pyproject = make_pyproject(name, version, deps, dev_deps, requires_python,
                                    (rel_dir == "." ? std::filesystem::path("pyproject.toml")
                                                    : rel_dir / "pyproject.toml"));
    const std::string pkg_dir = normalize_pypi_path(name);
    const std::string module_id =
        pkg_dir.empty() ? "pkg" : [&pkg_dir]() {
            std::string s = pkg_dir;
            std::replace(s.begin(), s.end(), '-', '_');
            return s;
        }();
    const auto base = (rel_dir == ".") ? std::filesystem::path{} : rel_dir;
    write_file(base / "src" / module_id / "__init__.py",
               "__version__ = \"" + version + "\"\n");
    return pyproject;
}

CommandResult
TempWorkspace::run_command(const std::vector<std::string>& argv,
                           const std::vector<std::pair<std::string, std::string>>& env_overrides,
                           const std::filesystem::path& cwd, int timeout_ms,
                           bool merge_stderr) const {
    yv::unix_util::SubprocessOptions opts;
    opts.cwd = cwd.empty() ? root_ : path(cwd);
    opts.capture_stdout = true;
    opts.capture_stderr = true;
    opts.merge_stderr = merge_stderr;
    opts.timeout_ms = timeout_ms;

    // Детерминированный порядок применения env: более поздние значения перезаписывают ранние.
    auto set_env = [&opts](std::string key, std::string value) {
        for (auto& kv : opts.env_set) {
            if (kv.first == key) {
                kv.second = std::move(value);
                return;
            }
        }
        opts.env_set.emplace_back(std::move(key), std::move(value));
    };

    const auto home = home_dir();
    const auto cache = cache_dir();
    const auto state = state_dir();
    const auto archive = archive_dir();
    const auto bin = bin_dir();
    const auto py_install = python_dir() / "install";
    const auto py_bin = python_dir() / "bin";
    const auto tool_dir = root_ / "tools";
    const auto tool_bin = root_ / "bin";

    set_env("HOME", home.string());
    set_env("XDG_CACHE_HOME", (cache / "xdg-cache").string());
    set_env("XDG_CONFIG_HOME", (home / ".config").string());
    set_env("XDG_DATA_HOME", (home / ".local" / "share").string());
    set_env("XDG_STATE_HOME", (state / "xdg-state").string());

    // Переменные yv и совместимые переменные uv (для паритета с uv-test).
    set_env("YV_CACHE_DIR", cache.string());
    set_env("UV_CACHE_DIR", cache.string());
    set_env("YV_STATE_DIR", state.string());
    set_env("UV_STATE_DIR", state.string());
    set_env("YV_ARCHIVE_DIR", archive.string());
    set_env("UV_ARCHIVE_DIR", archive.string());
    set_env("YV_PYTHON_INSTALL_DIR", py_install.string());
    set_env("UV_PYTHON_INSTALL_DIR", py_install.string());
    set_env("YV_PYTHON_BIN_DIR", py_bin.string());
    set_env("UV_PYTHON_BIN_DIR", py_bin.string());
    set_env("YV_TOOL_DIR", tool_dir.string());
    set_env("UV_TOOL_DIR", tool_dir.string());
    set_env("YV_TOOL_BIN_DIR", tool_bin.string());
    set_env("UV_TOOL_BIN_DIR", tool_bin.string());
    set_env("PATH", bin.string() + ":/usr/local/bin:/usr/bin:/bin");
    set_env("NO_COLOR", "1");
    set_env("TERM", "dumb");

    for (const auto& [k, v] : env_overrides) {
        set_env(format_env_value(k), format_env_value(v));
    }

    const auto start = std::chrono::steady_clock::now();
    auto sub = yv::unix_util::run_subprocess(argv, opts);
    const auto end = std::chrono::steady_clock::now();

    CommandResult res;
    res.exit_code = sub.exit_code;
    res.signal = sub.signal;
    res.stdout_str = std::move(sub.stdout_str);
    res.stderr_str = std::move(sub.stderr_str);
    res.timed_out = sub.timed_out;
    res.exec_failed = sub.exec_failed;
    res.duration =
        std::chrono::duration_cast<std::chrono::milliseconds>(end - start);
    return res;
}

CommandResult
TempWorkspace::run_yv(const std::filesystem::path& yv_bin, const std::vector<std::string>& args,
                      const std::vector<std::pair<std::string, std::string>>& env_overrides,
                      const std::filesystem::path& cwd, int timeout_ms, bool merge_stderr) const {
    std::vector<std::string> argv;
    argv.reserve(args.size() + 1);
    argv.push_back(yv_bin.string());
    argv.insert(argv.end(), args.begin(), args.end());

    const auto effective_cwd = cwd.empty() ? workspace_dir() : cwd;
    return run_command(argv, env_overrides, effective_cwd, timeout_ms, merge_stderr);
}

std::string TempWorkspace::normalize(std::string_view text, NormalizeOptions extra) const {
    if (extra.root_dir.empty()) {
        extra.root_dir = root_;
    }
    if (extra.home_dir.empty()) {
        extra.home_dir = root_ / "home";
    }
    if (extra.cache_dir.empty()) {
        extra.cache_dir = root_ / "cache";
    }
    if (extra.venv_dir.empty()) {
        extra.venv_dir = root_ / "venv";
    }
    return normalize_output(text, extra);
}

// ============================================================
// TestContext
// ============================================================

TestContext::TestContext(std::string prefix, Retention retention)
    : workspace_(std::move(prefix), retention) {}

void TestContext::set_env(std::string name, std::string value) {
    for (auto& kv : env_) {
        if (kv.first == name) {
            kv.second = std::move(value);
            return;
        }
    }
    env_.emplace_back(std::move(name), std::move(value));
}

CommandResult
TestContext::run_command(const std::vector<std::string>& argv,
                         const std::vector<std::pair<std::string, std::string>>& env_overrides,
                         const std::filesystem::path& cwd, int timeout_ms,
                         bool merge_stderr) const {
    std::vector<std::pair<std::string, std::string>> combined = env_;
    combined.insert(combined.end(), env_overrides.begin(), env_overrides.end());
    return workspace_.run_command(argv, combined, cwd, timeout_ms, merge_stderr);
}

CommandResult
TestContext::run_yv(const std::vector<std::string>& args,
                    const std::vector<std::pair<std::string, std::string>>& env_overrides,
                    const std::filesystem::path& cwd, int timeout_ms, bool merge_stderr) const {
    if (yv_bin_.empty()) {
        throw std::logic_error("TestContext::run_yv: yv_bin is not set");
    }
    std::vector<std::pair<std::string, std::string>> combined = env_;
    combined.insert(combined.end(), env_overrides.begin(), env_overrides.end());
    return workspace_.run_yv(yv_bin_, args, combined, cwd, timeout_ms, merge_stderr);
}

// ============================================================
// Функции обратной совместимости
// ============================================================

std::filesystem::path temp_dir() {
    std::error_code ec;
    std::filesystem::path base = std::filesystem::temp_directory_path(ec);
    if (ec || base.empty()) {
        base = "/tmp";
    }
    auto dir = base / ("yv-test-" + std::to_string(next_unique_id()));
    std::filesystem::create_directories(dir, ec);
    return dir;
}

bool create_test_package(const std::filesystem::path& dir, const std::string& name) {
    std::error_code ec;
    std::filesystem::create_directories(dir / "src" / name, ec);
    if (ec) {
        return false;
    }
    {
        std::ofstream ofs(dir / "pyproject.toml");
        if (!ofs) {
            return false;
        }
        ofs << "[project]\nname = \"" << name << "\"\nversion = \"0.1.0\"\n";
    }
    {
        std::ofstream ofs(dir / "src" / name / "__init__.py");
        if (!ofs) {
            return false;
        }
        ofs << "__version__ = \"0.1.0\"\n";
    }
    return true;
}

} // namespace yv::test_util
