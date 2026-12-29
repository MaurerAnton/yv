#include "yv/version.hpp"
#include "yv/macros.hpp"
#include "yv/performance_memory_allocator.hpp"
#include "yv/threads.hpp"
#include "yv/unix.hpp"
#include "yv/windows.hpp"
#include "yv/static.hpp"
#include "yv/dirs.hpp"
#include "yv/state.hpp"
#include "yv/errors.hpp"
#include "yv/warnings.hpp"
#include "yv/console.hpp"
#include "yv/logging.hpp"
#include "yv/preview.hpp"
#include "yv/globfilter.hpp"
#include "yv/shell.hpp"
#include "yv/fs.hpp"

#include <atomic>
#include <cassert>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <numeric>
#include <sstream>
#include <string>
#include <vector>

static int g_passed = 0;

#define TEST_ASSERT(cond)                                                                   \
    do {                                                                                    \
        if (!(cond)) {                                                                      \
            std::cerr << "FAIL: " << __FILE__ << ":" << __LINE__ << " (" << #cond << ")\n"; \
            std::exit(1);                                                                   \
        }                                                                                   \
    } while (0)

#define RUN_TEST(fn)                          \
    do {                                      \
        std::cout << "[RUN] " #fn "... ";     \
        std::cout.flush();                    \
        fn();                                 \
        std::cout << "OK\n";                  \
        ++g_passed;                           \
    } while (0)

// ============================================================
// yv-version
// ============================================================
static void test_version() {
    TEST_ASSERT(std::string(yv::version()) == "0.14.0");
    TEST_ASSERT(std::string(yv::short_commit_hash()).empty());
    TEST_ASSERT(std::string(yv::commit_date()).empty());
    auto info = yv::VersionInfo::current();
    TEST_ASSERT(info.version == "0.14.0");
    TEST_ASSERT(info.to_string() == "0.14.0");
}

// ============================================================
// yv-macros
// ============================================================
static void test_macros() {
    struct NonCopyableTest {
        YV_NONCOPYABLE(NonCopyableTest);
        NonCopyableTest() = default;
    };
    static_assert(yv::macros::NonCopyable<NonCopyableTest>);
    TEST_ASSERT(std::string(YV_STRINGIFY(hello_world)) == "hello_world");
    int YV_CONCAT(my_var_, 42) = 7;
    TEST_ASSERT(my_var_42 == 7);
    TEST_ASSERT(YV_LIKELY(true));
    TEST_ASSERT(!YV_UNLIKELY(false));
}

// ============================================================
// yv-performance-memory-allocator
// ============================================================
static void test_performance_memory_allocator() {
    yv::allocator::TrackingMetrics::reset();
    yv::allocator::TrackingMetrics::record_alloc(1024);
    yv::allocator::TrackingMetrics::record_dealloc(256);
    TEST_ASSERT(yv::allocator::TrackingMetrics::alloc_count() == 1);
    TEST_ASSERT(yv::allocator::TrackingMetrics::dealloc_count() == 1);
    TEST_ASSERT(yv::allocator::TrackingMetrics::live_bytes() == 768);
    auto stats = yv::allocator::get_allocator_stats();
    (void)stats;
    TEST_ASSERT(std::string(yv::allocator::allocator_name()).size() > 0);
}

// ============================================================
// yv-threads
// ============================================================
static void test_threads() {
    TEST_ASSERT(yv::threads::min_stack_size() >= yv::threads::MIN_STACK_SIZE);
    TEST_ASSERT(yv::threads::default_concurrency() >= 1);

    yv::threads::ThreadPool pool({.num_threads = 4, .stack_size = yv::threads::DEFAULT_STACK_SIZE});
    TEST_ASSERT(pool.worker_count() == 4);

    auto fut1 = pool.submit([](int a, int b) { return a + b; }, 20, 22);
    TEST_ASSERT(fut1.get() == 42);

    std::atomic<int> sum{0};
    pool.parallel_for(0, 100, [&](std::size_t i) {
        sum.fetch_add(static_cast<int>(i), std::memory_order_relaxed);
    });
    TEST_ASSERT(sum.load() == 4950);
}

// ============================================================
// yv-unix
// ============================================================
static void test_unix() {
    using namespace yv::unix_util;

    // Базовый вывод и код возврата
    auto r1 = run_subprocess({"/bin/echo", "hello_yv"});
    TEST_ASSERT(r1.ok());
    TEST_ASSERT(r1.exit_code == 0);
    TEST_ASSERT(r1.stdout_str == "hello_yv\n");

    // stderr и раздельный захват
    auto r2 = run_subprocess({"/bin/sh", "-c", "printf out; printf err >&2"});
    TEST_ASSERT(r2.exit_code == 0);
    TEST_ASSERT(r2.stdout_str == "out");
    TEST_ASSERT(r2.stderr_str == "err");

    // Объединение stderr в stdout
    SubprocessOptions merge_opts;
    merge_opts.merge_stderr = true;
    auto r3 = run_subprocess({"/bin/sh", "-c", "printf A; printf B >&2"}, merge_opts);
    TEST_ASSERT(r3.exit_code == 0);
    TEST_ASSERT(r3.stdout_str == "AB");

    // Передача stdin через pipe
    SubprocessOptions stdin_opts;
    stdin_opts.stdin_data = "pipe_payload_123";
    auto r4 = run_subprocess({"/bin/cat"}, stdin_opts);
    TEST_ASSERT(r4.ok());
    TEST_ASSERT(r4.stdout_str == "pipe_payload_123");

    // cwd и переменные окружения
    SubprocessOptions env_opts;
    env_opts.cwd = "/tmp";
    env_opts.env_set = {{"YV_TEST_KEY", "val42"}};
    auto r5 = run_subprocess({"/bin/sh", "-c", "pwd; printf \"$YV_TEST_KEY\""}, env_opts);
    TEST_ASSERT(r5.exit_code == 0);
    TEST_ASSERT(r5.stdout_str.find("/tmp") == 0);
    TEST_ASSERT(r5.stdout_str.find("val42") != std::string::npos);

    // Несуществующая программа -> exec_failed (без падения)
    auto r6 = run_subprocess({"/nonexistent/binary_xyz_999"});
    TEST_ASSERT(r6.exec_failed);
    TEST_ASSERT(!r6.ok());

    // Таймаут
    SubprocessOptions timeout_opts;
    timeout_opts.timeout_ms = 100;
    auto r7 = run_subprocess({"/bin/sleep", "5"}, timeout_opts);
    TEST_ASSERT(r7.timed_out);

    // RLIMIT_NOFILE
    auto lim = adjust_open_file_limit();
    if (std::holds_alternative<uint64_t>(lim)) {
        TEST_ASSERT(std::get<uint64_t>(lim) >= 1);
    }

    // Обработчик Ctrl+C
    install_ctrlc_handler();
    TEST_ASSERT(!is_interrupted());
}

// ============================================================
// yv-windows
// ============================================================
static void test_windows() {
    TEST_ASSERT(!yv::windows_util::is_wine());
    std::string p = yv::windows_util::prepend_path("/usr/bin", "/opt/bin");
    TEST_ASSERT(p.find("/opt/bin") == 0);
    std::string exp = yv::windows_util::expand_env_vars("100%%");
    TEST_ASSERT(exp == "100%%");
    yv::windows_util::CtrlHandlerError err;
    TEST_ASSERT(yv::windows_util::install_ctrl_handler(&err));
}

// ============================================================
// yv-static
// ============================================================
static void test_static_env() {
    using namespace yv::statics;
    TEST_ASSERT(EnvVars::UV == "UV");
    TEST_ASSERT(EnvVars::UV_OFFLINE == "UV_OFFLINE");
    TEST_ASSERT(EnvVars::UV_S3_ENDPOINT_URL == "UV_S3_ENDPOINT_URL");
    TEST_ASSERT(EnvVars::UV_LOCK_TIMEOUT == "UV_LOCK_TIMEOUT");
    TEST_ASSERT(EnvVars::YV_LOG == "YV_LOG");

    // Fallback UV -> YV
    ::unsetenv("UV_TEST_FALLBACK_VAR");
    ::setenv("YV_TEST_FALLBACK_VAR", "fallback_val", 1);
    auto v = get_env_with_yv_fallback("UV_TEST_FALLBACK_VAR", "YV_TEST_FALLBACK_VAR");
    TEST_ASSERT(v.has_value() && *v == "fallback_val");
    ::setenv("UV_TEST_FALLBACK_VAR", "uv_val", 1);
    auto v2 = get_env_with_yv_fallback("UV_TEST_FALLBACK_VAR", "YV_TEST_FALLBACK_VAR");
    TEST_ASSERT(v2.has_value() && *v2 == "uv_val");
    ::unsetenv("UV_TEST_FALLBACK_VAR");
    ::unsetenv("YV_TEST_FALLBACK_VAR");

    // boolish
    ::unsetenv("YV_TEST_BOOL");
    TEST_ASSERT(!parse_boolish_environment_variable("YV_TEST_BOOL").has_value());
    ::setenv("YV_TEST_BOOL", "yes", 1);
    TEST_ASSERT(parse_boolish_environment_variable("YV_TEST_BOOL") == true);
    ::setenv("YV_TEST_BOOL", "OFF", 1);
    TEST_ASSERT(parse_boolish_environment_variable("YV_TEST_BOOL") == false);
    ::setenv("YV_TEST_BOOL", "invalid_xyz", 1);
    bool threw = false;
    try {
        (void)parse_boolish_environment_variable("YV_TEST_BOOL");
    } catch (const InvalidEnvironmentVariable&) {
        threw = true;
    }
    TEST_ASSERT(threw);
    ::unsetenv("YV_TEST_BOOL");

    // usize
    ::setenv("YV_TEST_USIZE", "128", 1);
    TEST_ASSERT(parse_usize_environment_variable("YV_TEST_USIZE") == 128);
    ::unsetenv("YV_TEST_USIZE");

    // duration
    ::setenv("YV_TEST_DUR", "45s", 1);
    auto d = parse_duration_environment_variable("YV_TEST_DUR");
    TEST_ASSERT(d.has_value() && d->count() == 45000);
    ::unsetenv("YV_TEST_DUR");

    // known stdlib
    TEST_ASSERT(is_known_standard_library_package(12, "os"));
    TEST_ASSERT(is_known_standard_library_package(12, "asyncio"));
    TEST_ASSERT(!is_known_standard_library_package(12, "nonexistent_pkg_xyz"));
    TEST_ASSERT(is_known_standard_library_package(14, "annotationlib"));
}

// ============================================================
// yv-dirs / yv-state
// ============================================================
static void test_dirs_and_state() {
    auto h = yv::dirs::home();
    TEST_ASSERT(!h.empty());
    auto c = yv::dirs::user_cache_dir();
    TEST_ASSERT(c.has_value() && !c->empty());
    auto cfg = yv::dirs::user_uv_config_dir();
    TEST_ASSERT(cfg.has_value() && !cfg->empty());
    auto py = yv::dirs::user_python_dir();
    TEST_ASSERT(py.has_value());
    auto tools = yv::dirs::user_tools_dir();
    TEST_ASSERT(tools.has_value());
    auto creds = yv::dirs::user_credentials_dir();
    TEST_ASSERT(creds.has_value());

    auto tmp_store = yv::state::StateStore::temp();
    TEST_ASSERT(tmp_store.is_temp());
    TEST_ASSERT(tmp_store.init());
    TEST_ASSERT(std::filesystem::is_directory(tmp_store.root()));
    auto b = tmp_store.bucket(yv::state::StateBucket::ManagedPython);
    TEST_ASSERT(b.filename() == "python");
    TEST_ASSERT(tmp_store.bucket(yv::state::StateBucket::Tools).filename() == "tools");
    TEST_ASSERT(tmp_store.bucket(yv::state::StateBucket::Credentials).filename() == "credentials");
    TEST_ASSERT(tmp_store.bucket(yv::state::StateBucket::Environments).filename() == "environments");
}

// ============================================================
// yv-errors
// ============================================================
static void test_errors() {
    using namespace yv;

    Hints hints;
    hints.push(Hint("any hint"));
    hints.push(Hint("last hint", HintOrdering::Last));
    hints.push(Hint("first hint", HintOrdering::First));
    hints.extend(Hints("any hint")); // дедупликация
    TEST_ASSERT(hints.size() == 3);

    auto ordered = hints.get();
    TEST_ASSERT(ordered.size() == 3);
    TEST_ASSERT(ordered[0] == "first hint");
    TEST_ASSERT(ordered[1] == "any hint");
    TEST_ASSERT(ordered[2] == "last hint");

    Error err("outer error", hints);
    ErrorOptions opts;
    opts.with_level("error").with_color("31").with_nested_hints().with_color_enabled(false);
    std::string rendered = format_error_chain_with_options(err, hints, opts);
    TEST_ASSERT(rendered.find("error: outer error") != std::string::npos);
    TEST_ASSERT(rendered.find("hint: first hint") != std::string::npos);

    TEST_ASSERT(format_bytes(1) == "1 byte");
    TEST_ASSERT(format_bytes(5) == "5 bytes");
    TEST_ASSERT(is_broken_pipe_errno(EPIPE));
    Error pipe_err("Broken pipe");
    TEST_ASSERT(is_broken_pipe(pipe_err));
}

// ============================================================
// yv-warnings
// ============================================================
static void test_warnings() {
    yv::disable();
    TEST_ASSERT(!yv::is_enabled());
    {
        yv::ScopedWarnings guard(true);
        TEST_ASSERT(yv::is_enabled());
        yv::warn_user("test warning");
        yv::warn_user_once("dedup warning once");
        yv::warn_user_once("dedup warning once");
    }
    TEST_ASSERT(!yv::is_enabled());
}

// ============================================================
// yv-console / yv-logging
// ============================================================
static void test_console_and_logging() {
    TEST_ASSERT(yv::strip_ansi("\033[31mhello\033[0m \033[1mworld\033[0m") == "hello world");
    auto [q, unit] = yv::human_readable_bytes(1024);
    TEST_ASSERT(q == 1.0 && unit == "KiB");
    auto [q2, unit2] = yv::human_readable_bytes(1536);
    TEST_ASSERT(q2 == 1.5 && unit2 == "KiB");
    TEST_ASSERT(yv::format_human_readable_bytes(0) == "0B");
    TEST_ASSERT(yv::format_human_readable_bytes(1024) == "1KiB");
    TEST_ASSERT(yv::format_human_readable_bytes(1024 * 1024 - 512, 0) == "1MiB");

    TEST_ASSERT(yv::resolve_color_choice(yv::ColorChoice::Always, false) == yv::ColorChoice::Always);
    TEST_ASSERT(yv::resolve_color_choice(yv::ColorChoice::Never, true) == yv::ColorChoice::Never);

    yv::UvFormat fmt(false, true, false, false);
    std::string line = fmt.format("uv", 2, "\033[32mrefreshed\033[0m", "");
    TEST_ASSERT(line.find("refreshed") != std::string::npos);
    TEST_ASSERT(line.find('\033') == std::string::npos);

    TEST_ASSERT(yv::parse_log_level_from_env("debug") == "debug");
    TEST_ASSERT(yv::parse_log_level_from_env("warn,uv=info") == "info");
}

// ============================================================
// yv-preview
// ============================================================
static void test_preview() {
    using namespace yv::preview;
    TEST_ASSERT(all_feature_metadata().size() == 59);

    auto p = Preview::from_str("python-install-default");
    TEST_ASSERT(p.is_enabled(PreviewFeature::PythonInstallDefault));
    TEST_ASSERT(p.to_string() == "python-install-default");

    auto p2 = Preview::from_str("json-output,pylock");
    TEST_ASSERT(p2.is_enabled(PreviewFeature::JsonOutput));
    TEST_ASSERT(p2.is_enabled(PreviewFeature::Pylock));
    TEST_ASSERT(p2.to_string() == "json-output,pylock");

    // Алиасы
    auto p_fmt = Preview::from_str("format");
    TEST_ASSERT(p_fmt.is_enabled(PreviewFeature::FormatCommand));
    auto p_audit = Preview::from_str("audit,check");
    TEST_ASSERT(p_audit.is_enabled(PreviewFeature::AuditCommand));
    TEST_ASSERT(p_audit.is_enabled(PreviewFeature::CheckCommand));

    // Display
    TEST_ASSERT(Preview().to_string() == "disabled");
    TEST_ASSERT(Preview::all().to_string() == "enabled");

    // Неизвестная фича игнорируется
    auto p_unk = Preview::from_str("unknown-feature-xyz,pylock");
    TEST_ASSERT(p_unk.is_enabled(PreviewFeature::Pylock));
    TEST_ASSERT(!p_unk.is_enabled(PreviewFeature::JsonOutput));

    // Пустое имя -> ошибка
    bool threw = false;
    try {
        (void)Preview::from_str("pylock,");
    } catch (const EmptyPreviewFeatureNameError&) {
        threw = true;
    }
    TEST_ASSERT(threw);

    // Глобальное состояние
    {
        ScopedPreviewFeatures guard({PreviewFeature::Pylock, PreviewFeature::WorkspaceMetadata});
        TEST_ASSERT(is_enabled(PreviewFeature::Pylock));
        TEST_ASSERT(is_enabled(PreviewFeature::WorkspaceMetadata));
        TEST_ASSERT(!is_enabled(PreviewFeature::InitProjectFlag));
    }
    {
        ScopedPreviewFeatures guard({PreviewFeature::InitProjectFlag});
        TEST_ASSERT(is_enabled(PreviewFeature::InitProjectFlag));
        TEST_ASSERT(!is_enabled(PreviewFeature::Pylock));
    }
}

// ============================================================
// yv-globfilter
// ============================================================
static void test_globfilter() {
    using namespace yv::globfilter;

    // Валидные паттерны PEP 639
    for (const char* pat : {
             "licenses/*.txt",
             "licenses/**/*.txt",
             "LICEN[CS]E.txt",
             "LICEN?E.txt",
             "[a-z].txt",
             "[a-z._-].txt",
             "*/**",
             "LICENSE..txt",
             "LICENSE_file-1.txt",
             "src/**",
         }) {
        auto g = PortableGlob::parse(pat, PortableGlobParser::Pep639);
        TEST_ASSERT(!g.pattern().empty());
    }

    // Ошибки PEP 639
    auto expect_parse_err = [](const char* pat, PortableGlobParser mode) {
        bool threw = false;
        try {
            (void)PortableGlob::parse(pat, mode);
        } catch (const PortableGlobError&) {
            threw = true;
        }
        return threw;
    };
    TEST_ASSERT(expect_parse_err("..", PortableGlobParser::Pep639));
    TEST_ASSERT(expect_parse_err("licenses/..", PortableGlobParser::Pep639));
    TEST_ASSERT(expect_parse_err("licenses/LICEN!E.txt", PortableGlobParser::Pep639));
    TEST_ASSERT(expect_parse_err("******", PortableGlobParser::Pep639));
    TEST_ASSERT(expect_parse_err("licenses/**license", PortableGlobParser::Pep639));
    TEST_ASSERT(expect_parse_err("licenses/***/licenses.csv", PortableGlobParser::Pep639));
    TEST_ASSERT(expect_parse_err(R"(licenses\eula.txt)", PortableGlobParser::Pep639));
    TEST_ASSERT(expect_parse_err(R"(licenses\\MIT.txt)", PortableGlobParser::Uv));
    TEST_ASSERT(expect_parse_err(R"(licenses\/MIT.txt)", PortableGlobParser::Uv));

    // Расширенное экранирование в Uv-режиме
    auto g_uv = PortableGlob::parse(R"(**/\@test)", PortableGlobParser::Uv);
    TEST_ASSERT(g_uv.is_match(std::filesystem::path("foo/@test")));
    TEST_ASSERT(g_uv.is_match(std::filesystem::path("@test")));
    TEST_ASSERT(!g_uv.is_match(std::filesystem::path("foo/xtest")));

    // Матчинг сложных паттернов
    auto g_star = PortableGlob::parse("licenses/*.txt");
    TEST_ASSERT(g_star.is_match(std::filesystem::path("licenses/LICENSE.txt")));
    TEST_ASSERT(!g_star.is_match(std::filesystem::path("licenses/sub/LICENSE.txt")));
    TEST_ASSERT(!g_star.is_match(std::filesystem::path("licenses/LICENSE.md")));

    auto g_rec = PortableGlob::parse("licenses/**/*.txt");
    TEST_ASSERT(g_rec.is_match(std::filesystem::path("licenses/a.txt")));
    TEST_ASSERT(g_rec.is_match(std::filesystem::path("licenses/sub/deep/a.txt")));
    TEST_ASSERT(!g_rec.is_match(std::filesystem::path("licenses/a.md")));

    auto g_cls = PortableGlob::parse("[a-z][0-9]?.txt");
    TEST_ASSERT(g_cls.is_match(std::filesystem::path("a1x.txt")));
    TEST_ASSERT(!g_cls.is_match(std::filesystem::path("A1x.txt")));

    // Фигурные скобки (расширение в общем matcher)
    TEST_ASSERT(matches("*.{py,pyi}", "mod.py"));
    TEST_ASSERT(matches("*.{py,pyi}", "mod.pyi"));
    TEST_ASSERT(!matches("*.{py,pyi}", "mod.rs"));

    // Negated класс [!a-z]
    TEST_ASSERT(matches("[!0-9].txt", "a.txt"));
    TEST_ASSERT(!matches("[!0-9].txt", "5.txt"));

    // GlobDirFilter: точный паритет с тестом upstream glob_dir_filter.rs
    const std::vector<std::string> patterns = {
        "path1/*",
        "path2/dir2",
        "path3/dir3/subdir/a.txt",
        "path4/**/*",
        "path5",
    };
    auto matcher = GlobDirFilter::from_patterns(patterns);
    TEST_ASSERT(matcher.match_directory(std::filesystem::path("")));
    TEST_ASSERT(matcher.match_directory(std::filesystem::path("path1/dir1")));
    TEST_ASSERT(matcher.match_directory(std::filesystem::path("path2/dir2")));
    TEST_ASSERT(matcher.match_directory(std::filesystem::path("path3/dir3")));
    TEST_ASSERT(matcher.match_directory(std::filesystem::path("path4/dir4")));
    TEST_ASSERT(!matcher.match_directory(std::filesystem::path("path5/dir5")));
}

// ============================================================
// yv-shell
// ============================================================
static void test_shell() {
    using namespace yv::shell;

    TEST_ASSERT(ShellMethods::from_str("bash") == Shell::Bash);
    TEST_ASSERT(ShellMethods::from_str("zsh") == Shell::Zsh);
    TEST_ASSERT(ShellMethods::from_str("fish") == Shell::Fish);
    TEST_ASSERT(ShellMethods::from_str("pwsh") == Shell::Powershell);
    TEST_ASSERT(ShellMethods::from_str("cmd") == Shell::Cmd);
    TEST_ASSERT(ShellMethods::from_str("nu") == Shell::Nushell);
    TEST_ASSERT(ShellMethods::from_str("unknown_shell") == std::nullopt);

    TEST_ASSERT(ShellMethods::from_shell_path("/bin/bash") == Shell::Bash);
    TEST_ASSERT(ShellMethods::from_shell_path("/usr/bin/zsh") == Shell::Zsh);
    TEST_ASSERT(!ShellMethods::from_shell_path("/opt/custom_shell").has_value());

    // Цитирование
    TEST_ASSERT(shlex_posix("/usr/bin/python3.12") == "/usr/bin/python3.12");
    TEST_ASSERT(shlex_posix("") == "''");
    TEST_ASSERT(shlex_posix("Testing's/$venv;activate") == R"('Testing'"'"'s/$venv;activate')");
    TEST_ASSERT(shlex_windows("C:\\Program Files\\Python.exe", Shell::Powershell) ==
                "& \"C:\\Program Files\\Python.exe\"");
    TEST_ASSERT(shlex_windows("C:\\Program Files\\Python.exe", Shell::Cmd) ==
                "\"C:\\Program Files\\Python.exe\"");

    // prepend_path
    auto bash_prep = ShellMethods::prepend_path(Shell::Bash, "/opt/bin");
    TEST_ASSERT(bash_prep.has_value() && *bash_prep == "export PATH=\"/opt/bin:$PATH\"");
    auto fish_prep = ShellMethods::prepend_path(Shell::Fish, "/opt/bin");
    TEST_ASSERT(fish_prep.has_value() && *fish_prep == "fish_add_path \"/opt/bin\"");
    TEST_ASSERT(!ShellMethods::prepend_path(Shell::Nushell, "/opt/bin").has_value());

    // EnvModification
    auto mod = EnvModification::set_env("FOO", "bar");
    TEST_ASSERT(mod.to_command(Shell::Bash) == "export FOO=\"bar\"");
    TEST_ASSERT(mod.to_command(Shell::Fish) == "set -gx FOO \"bar\"");

    // configuration_files + update_configuration_file
    yv::fs_util::TempDir tmp("yv-shell-test-");
    auto rc = tmp.path() / ".bashrc";
    TEST_ASSERT(update_configuration_file(rc, "export PATH=\"/opt/bin:$PATH\"") ==
                ConfigurationUpdate::Created);
    TEST_ASSERT(update_configuration_file(rc, "export PATH=\"/opt/bin:$PATH\"") ==
                ConfigurationUpdate::Unchanged);
    TEST_ASSERT(update_configuration_file(rc, "export PATH=\"/opt/other:$PATH\"") ==
                ConfigurationUpdate::Updated);

    // Shell::from_env с переменной FISH_VERSION
    ::unsetenv("NU_VERSION");
    ::setenv("FISH_VERSION", "3.6.0", 1);
    TEST_ASSERT(ShellMethods::from_env() == Shell::Fish);
    ::unsetenv("FISH_VERSION");

    // WindowsRunnable
    auto argv = WindowsRunnable::from_script_path(tmp.path(), "mytool");
    TEST_ASSERT(argv.size() == 1 && argv[0] == "mytool");
}

// ============================================================
// yv-fs
// ============================================================
static void test_fs() {
    using namespace yv::fs_util;

    // Нормализация путей
    TEST_ASSERT(normalize_path("foo/./bar/../baz").string() == "foo/baz");
    TEST_ASSERT(normalize_path("/a//b/./c").string() == "/a/b/c");
    TEST_ASSERT(normalize_path("./.").empty());

    auto abs_ok = normalize_absolute_path("/a/b/../c/./d");
    TEST_ASSERT(abs_ok.has_value() && abs_ok->string() == "/a/c/d");
    auto abs_err = normalize_absolute_path("/a/../../c");
    TEST_ASSERT(!abs_err.has_value());

    // relative_to (точные примеры из upstream uv-fs/src/path.rs)
    auto rel1 = relative_to("/home/ferris/carcinization/lib/python/site-packages/foo/__init__.py",
                            "/home/ferris/carcinization/lib/python/site-packages");
    TEST_ASSERT(rel1.has_value() && rel1->string() == "foo/__init__.py");
    auto rel2 = relative_to("/home/ferris/carcinization/lib/marker.txt",
                            "/home/ferris/carcinization/lib/python/site-packages");
    TEST_ASSERT(rel2.has_value() && rel2->string() == "../../marker.txt");
    auto rel3 = relative_to("/home/ferris/carcinization/bin/foo_launcher",
                            "/home/ferris/carcinization/lib/python/site-packages");
    TEST_ASSERT(rel3.has_value() && rel3->string() == "../../../bin/foo_launcher");

    // TempDir + write_atomic + write_atomic_preserve
    TempDir tmp("yv-fs-test-");
    TEST_ASSERT(std::filesystem::is_directory(tmp.path()));

    auto f1 = tmp.path() / "hello.txt";
    write_atomic(f1, "hello atomic");
    TEST_ASSERT(read_to_string_transcode(f1) == "hello atomic");

    // Atomic write без потери симлинка
    auto real_file = tmp.path() / "real.txt";
    auto link_file = tmp.path() / "link.txt";
    write_atomic(real_file, "v1");
    std::filesystem::create_symlink(real_file, link_file);
    write_atomic_preserve(link_file, "v2");
    TEST_ASSERT(read_to_string_transcode(real_file) == "v2");
    TEST_ASSERT(std::filesystem::is_symlink(link_file));

    // clone_file / hardlink_or_copy
    auto src = tmp.path() / "src.bin";
    auto dst = tmp.path() / "dst.bin";
    write_atomic(src, "clone data 12345");
    (void)clone_file(src, dst);
    TEST_ASSERT(read_to_string_transcode(dst) == "clone data 12345");

    // link_dir (Copy / Hardlink / Clone, Merge)
    auto lsrc = tmp.path() / "lsrc";
    auto ldst = tmp.path() / "ldst";
    std::filesystem::create_directories(lsrc / "sub");
    write_atomic(lsrc / "a.txt", "aaa");
    write_atomic(lsrc / "sub" / "b.txt", "bbb");
    LinkOptions opts(LinkMode::Copy);
    auto used = link_dir(lsrc, ldst, opts);
    TEST_ASSERT(used == LinkMode::Copy);
    TEST_ASSERT(read_to_string_transcode(ldst / "a.txt") == "aaa");
    TEST_ASSERT(read_to_string_transcode(ldst / "sub" / "b.txt") == "bbb");

    // LockedFile: эксклюзивная блокировка, отказ no_wait, освобождение
    auto lock_path = tmp.path() / "lockfile";
    {
        auto lf1 = LockedFile::acquire(lock_path, LockedFileMode::Exclusive, "test-resource");
        TEST_ASSERT(lf1.is_locked());
        auto lf2 = LockedFile::acquire_no_wait(lock_path, LockedFileMode::Exclusive, "test-resource");
        TEST_ASSERT(!lf2.has_value());
        // Shared блокировка на другом дескрипторе того же процесса во flock тоже может быть
        // проверена через отдельный дочерний процесс/поток; проверяем основную эксклюзивность.
    }
    {
        auto lf3 = LockedFile::acquire(lock_path, LockedFileMode::Exclusive, "test-resource");
        TEST_ASSERT(lf3.is_locked());
    }

    // is_executable / make_executable / which
    auto script = tmp.path() / "myscript";
    write_atomic(script, "#!/bin/sh\necho hi\n");
    TEST_ASSERT(!is_executable(script));
    make_executable(script);
    TEST_ASSERT(is_executable(script));

    auto found = which("sh");
    TEST_ASSERT(found.has_value());

    // rm_rf (включая read-only файлы)
    auto ro_dir = tmp.path() / "ro_dir";
    std::filesystem::create_directories(ro_dir / "nested");
    auto ro_file = ro_dir / "nested" / "ro.txt";
    write_atomic(ro_file, "readonly");
    std::filesystem::permissions(ro_file, std::filesystem::perms::owner_read,
                                 std::filesystem::perm_options::replace);
    rm_rf(ro_dir);
    TEST_ASSERT(!std::filesystem::exists(ro_dir));

    // CACHEDIR.TAG, .gitignore, directories
    auto cache_sub = tmp.path() / "cache_dir";
    std::filesystem::create_directories(cache_sub / "child1");
    std::filesystem::create_directories(cache_sub / "child2");
    TEST_ASSERT(!has_cachedir_tag(cache_sub));
    ensure_cache_dir_tag(cache_sub);
    TEST_ASSERT(has_cachedir_tag(cache_sub));
    write_gitignore(cache_sub, "*\n");
    TEST_ASSERT(read_to_string_transcode(cache_sub / ".gitignore") == "*\n");
    auto dirs = directories(cache_sub);
    TEST_ASSERT(dirs.size() == 2);

    // UTF-16 LE BOM transcode
    auto u16_path = tmp.path() / "utf16.txt";
    {
        std::ofstream f(u16_path, std::ios::binary);
        f.put(static_cast<char>(0xFF));
        f.put(static_cast<char>(0xFE));
        f.put('H'); f.put('\0');
        f.put('i'); f.put('\0');
    }
    TEST_ASSERT(read_to_string_transcode(u16_path) == "Hi");
}

int main() {
    RUN_TEST(test_version);
    RUN_TEST(test_macros);
    RUN_TEST(test_performance_memory_allocator);
    RUN_TEST(test_threads);
    RUN_TEST(test_unix);
    RUN_TEST(test_windows);
    RUN_TEST(test_static_env);
    RUN_TEST(test_dirs_and_state);
    RUN_TEST(test_errors);
    RUN_TEST(test_warnings);
    RUN_TEST(test_console_and_logging);
    RUN_TEST(test_preview);
    RUN_TEST(test_globfilter);
    RUN_TEST(test_shell);
    RUN_TEST(test_fs);

    std::cout << "\nAll " << g_passed << " core foundation test suites passed!\n";
    return 0;
}
