#include "yv/settings.hpp"

#include <cassert>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <random>
#include <string>

using namespace yv::settings;
namespace fs = std::filesystem;

namespace {

struct ScopedEnv {
    std::string name;
    std::optional<std::string> old;

    ScopedEnv(std::string n, std::optional<std::string> val) : name(std::move(n)) {
        if (const char* cur = std::getenv(name.c_str())) {
            old = std::string(cur);
        }
        if (val.has_value()) {
            setenv(name.c_str(), val->c_str(), 1);
        } else {
            unsetenv(name.c_str());
        }
    }

    ~ScopedEnv() {
        if (old.has_value()) {
            setenv(name.c_str(), old->c_str(), 1);
        } else {
            unsetenv(name.c_str());
        }
    }
};

struct TempDir {
    fs::path path;
    explicit TempDir(const std::string& tag) {
        path = fs::temp_directory_path() / ("yv_settings_test_" + tag + "_" +
                                            std::to_string(std::random_device{}()));
        fs::create_directories(path);
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

void write_text(const fs::path& path, const std::string& content) {
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary);
    out << content;
}

} // namespace

void test_defaults() {
    auto s = ConfigSettings::defaults();
    assert(!s.index_url.empty());
    assert(s.index_url[0] == "https://pypi.org/simple/");
    assert(s.concurrency.downloads == 50);
    assert(s.concurrency.builds == 4);
    assert(s.concurrency.installs == 8);
    assert(s.link_mode == LinkMode::Symlink);
    assert(s.preview == PreviewMode::Disabled);
    assert(!s.no_build_isolation);
    std::cout << "  PASS: default config" << std::endl;
}

void test_modify() {
    auto s = ConfigSettings::defaults();
    s.no_cache = true;
    s.offline = true;
    s.reinstall = true;
    s.link_mode = LinkMode::Copy;
    assert(s.no_cache);
    assert(s.offline);
    assert(s.reinstall);
    assert(s.link_mode == LinkMode::Copy);
    std::cout << "  PASS: modify config" << std::endl;
}

void test_uv_toml_parse() {
    const std::string raw = R"(
index-url = "https://pypi.org/simple"
extra-index-url = ["https://extra.example/simple"]
find-links = ["https://links.example/pkg"]
no-index = false
index-strategy = "unsafe-best-match"
keyring-provider = "subprocess"
allow-insecure-host = ["internal.example", "dev.local:8080"]
native-tls = true
offline = true
no-cache = true
cache-dir = "/tmp/yv-cache"
preview = true
python-preference = "only-managed"
python-downloads = "never"
managed-python = true
resolution = "lowest-direct"
prerelease = "if-necessary-or-explicit"
fork-strategy = "requires-python"
exclude-newer = "2025-01-01T00:00:00Z"
link-mode = "hardlink"
compile-bytecode = true
no-binary = ["numpy", "scipy"]
no-build = ["cffi"]
no-build-isolation = true
no-build-isolation-package = ["hatchling"]
reinstall = true
upgrade = true
concurrent-downloads = 32
concurrent-builds = 6
concurrent-installs = 12
publish-url = "https://upload.pypi.org/legacy/"
check-url = "https://pypi.org/simple/"
torch-backend = "cu124"
required-version = ">=0.14.0"
exclude-dependencies = ["setuptools"]
override-dependencies = ["urllib3==2.2.1"]
constraint-dependencies = ["certifi<2026"]
environments = ["sys_platform == 'linux'"]
required-environments = ["sys_platform == 'linux'"]
default-groups = ["dev", "lint"]
no-sources = true
unknown-future-key = 123

[config-settings]
"my-pkg" = ["editable_mode=compat"]

[default-index]
name = "corp"
url = "https://pypi.corp.example/simple"
default = true

[[index]]
name = "pytorch"
url = "https://download.pytorch.org/whl/cu124"
explicit = true
)";
    Options opts = FilesystemOptions::parse_toml_string(raw, "uv.toml");
    assert(opts.index_url == "https://pypi.org/simple");
    assert(opts.extra_index_url && opts.extra_index_url->size() == 1);
    assert(opts.find_links && opts.find_links->at(0) == "https://links.example/pkg");
    assert(opts.no_index == false && opts.index_strategy == "unsafe-best-match");
    assert(opts.keyring_provider == "subprocess");
    assert(opts.allow_insecure_host && opts.allow_insecure_host->size() == 2);
    assert(opts.native_tls == true && opts.offline == true && opts.no_cache == true);
    assert(opts.cache_dir == "/tmp/yv-cache" && opts.preview == true);
    assert(opts.python_preference == "only-managed" && opts.python_downloads == "never");
    assert(opts.managed_python == true && opts.resolution == "lowest-direct");
    assert(opts.prerelease == "if-necessary-or-explicit" && opts.fork_strategy == "requires-python");
    assert(opts.exclude_newer == "2025-01-01T00:00:00Z" && opts.link_mode == "hardlink");
    assert(opts.compile_bytecode == true);
    assert(opts.no_binary && opts.no_binary->size() == 2 && opts.no_build && opts.no_build->size() == 1);
    assert(opts.no_build_isolation == true && opts.no_build_isolation_package && opts.no_build_isolation_package->size() == 1);
    assert(opts.reinstall == true && opts.upgrade == true);
    assert(opts.concurrent_downloads == 32u && opts.concurrent_builds == 6u && opts.concurrent_installs == 12u);
    assert(opts.publish_url == "https://upload.pypi.org/legacy/" && opts.check_url == "https://pypi.org/simple/");
    assert(opts.torch_backend == "cu124" && opts.required_version == ">=0.14.0");
    assert(opts.exclude_dependencies && opts.exclude_dependencies->size() == 1);
    assert(opts.override_dependencies && opts.override_dependencies->size() == 1);
    assert(opts.constraint_dependencies && opts.constraint_dependencies->size() == 1);
    assert(opts.environments && opts.environments->size() == 1);
    assert(opts.required_environments && opts.required_environments->size() == 1);
    assert(opts.default_groups && opts.default_groups->size() == 2 && opts.no_sources == true);
    assert(opts.config_settings && opts.config_settings->at("my-pkg").at(0) == "editable_mode=compat");
    assert(opts.default_index && opts.default_index->name == "corp");
    assert(opts.index && opts.index->size() == 1);
    assert(opts.unknown_keys.size() == 1 && opts.unknown_keys[0].find("unknown-future-key") != std::string::npos);
    std::cout << "  PASS: uv.toml parse" << std::endl;
}

void test_pyproject_parse() {
    const std::string raw = R"(
[project]
name = "demo"
version = "0.1.0"

[tool.uv]
index-url = "https://pypi.org/simple"
offline = true
link-mode = "copy"
config-settings = { my-pkg = ["a=1", "b=2"] }
managed = true
package = true
unknown-tool-key = "ignored"
)";
    auto parsed = FilesystemOptions::parse_pyproject_string(raw);
    assert(parsed.has_value());
    assert(parsed->index_url == "https://pypi.org/simple");
    assert(parsed->offline == true);
    assert(parsed->link_mode == "copy");
    assert(parsed->config_settings.has_value());
    assert(parsed->config_settings->at("my-pkg").size() == 2);
    assert(parsed->unknown_keys.size() == 1);

    // Поддержка [tool.yv] при отсутствии [tool.uv]
    auto yv_parsed = FilesystemOptions::parse_pyproject_string("[tool.yv]\nno-cache = true\n");
    assert(yv_parsed.has_value() && yv_parsed->no_cache == true);
    std::cout << "  PASS: pyproject.toml [tool.uv] parse" << std::endl;
}

void test_combine_precedence() {
    // Проверка приоритета: CLI > env > project > user > system.
    Options system_opts;
    system_opts.index_url = "https://system.example/simple";
    system_opts.cache_dir = "/sys/cache";
    system_opts.concurrent_downloads = 10u;

    Options user_opts;
    user_opts.cache_dir = "/user/cache";
    user_opts.concurrent_builds = 2u;

    Options project_opts;
    project_opts.offline = true;
    project_opts.concurrent_downloads = 20u;

    Options env_opts;
    env_opts.offline = false;
    env_opts.index_url = "https://env.example/simple";

    Options cli_opts;
    cli_opts.link_mode = "hardlink";

    auto fs_merged = project_opts.combine(user_opts.combine(system_opts));
    auto resolved = ResolvedSettings::combine(cli_opts, env_opts, fs_merged);

    // CLI задаёт link-mode
    assert(resolved.link_mode == yv::configuration::LinkMode::Hardlink);
    // env перекрывает project для offline и index-url
    assert(resolved.offline == false);
    assert(resolved.index_url.size() == 1 && resolved.index_url[0] == "https://env.example/simple");
    // project перекрывает user для concurrent-downloads и наследует builds из user
    assert(resolved.concurrent_downloads == 20u);
    assert(resolved.concurrent_builds == 2u);
    // user перекрывает system для cache_dir
    assert(resolved.cache_dir == "/user/cache");
    std::cout << "  PASS: combine precedence" << std::endl;
}

void test_discover_and_files() {
    TempDir tmp("discover");
    const fs::path proj = tmp.path / "project";
    const fs::path sub = proj / "sub";
    fs::create_directories(sub);

    // 1. Проект с pyproject.toml [tool.uv]
    write_text(proj / "pyproject.toml", R"(
[tool.uv]
offline = true
link-mode = "copy"
)");
    auto found1 = FilesystemOptions::discover(sub, std::nullopt, false, true);
    assert(found1.has_value());
    assert(found1->options.offline == true);
    assert(found1->options.link_mode == "copy");

    // 2. Локальный yv.toml перекрывает pyproject.toml и порождает предупреждение о маскировании
    write_text(proj / "yv.toml", R"(
link-mode = "hardlink"
)");
    auto found2 = FilesystemOptions::discover(sub, std::nullopt, false, true);
    assert(found2.has_value());
    assert(found2->options.link_mode == "hardlink");
    assert(!found2->options.offline.has_value());
    assert(!found2->options.unknown_keys.empty());

    // 3. uv.toml имеет приоритет над yv.toml
    write_text(proj / "uv.toml", "link-mode = \"clone\"\n");
    auto found3 = FilesystemOptions::discover(sub, std::nullopt, false, true);
    assert(found3.has_value());
    assert(found3->options.link_mode == "clone");

    // 4. no_config отключает обнаружение
    auto none = FilesystemOptions::discover(sub, std::nullopt, true, true);
    assert(!none.has_value());

    // 5. Явный файл конфигурации перекрывает обнаружение
    const fs::path custom = tmp.path / "custom.toml";
    write_text(custom, "link-mode = \"copy\"\nno-cache = true\n");
    auto explicit_found = FilesystemOptions::discover(sub, custom, false, true);
    assert(explicit_found.has_value());
    assert(explicit_found->options.link_mode == "copy");
    assert(explicit_found->options.no_cache == true);

    // 6. UV_CONFIG_FILE и YV_CONFIG_FILE
    {
        ScopedEnv e1("UV_NO_CONFIG", std::nullopt);
        ScopedEnv e2("UV_CONFIG_FILE", custom.string());
        auto env_file = FilesystemOptions::discover(sub, std::nullopt, false, true);
        assert(env_file.has_value() && env_file->options.no_cache == true);
    }
    {
        ScopedEnv e1("UV_NO_CONFIG", std::nullopt);
        ScopedEnv e2("UV_CONFIG_FILE", std::nullopt);
        ScopedEnv e3("YV_CONFIG_FILE", custom.string());
        auto yv_file = FilesystemOptions::discover(sub, std::nullopt, false, true);
        assert(yv_file.has_value() && yv_file->options.link_mode == "copy");
    }
    std::cout << "  PASS: discover & UV_CONFIG_FILE" << std::endl;
}

void test_env_overrides() {
    ScopedEnv e_index("UV_INDEX_URL", "https://env-index.example/simple");
    ScopedEnv e_offline("UV_OFFLINE", "true");
    ScopedEnv e_dl("UV_CONCURRENT_DOWNLOADS", "24");
    ScopedEnv e_link("UV_LINK_MODE", "symlink");
    ScopedEnv e_nocache("UV_NO_CACHE", "1");
    ScopedEnv e_find("UV_FIND_LINKS", "https://a.example https://b.example");

    Options env_opts = Options::from_env();
    auto resolved = ResolvedSettings::combine(Options{}, env_opts, Options{});
    assert(resolved.index_url.size() == 1 && resolved.index_url[0] == "https://env-index.example/simple");
    assert(resolved.offline == true);
    assert(resolved.concurrent_downloads == 24u);
    assert(resolved.link_mode == yv::configuration::LinkMode::Symlink);
    assert(resolved.no_cache == true);
    assert(resolved.find_links.size() == 2);

    // YV_* fallback при отсутствии UV_*
    {
        ScopedEnv yv_only("YV_TORCH_BACKEND", "cpu");
        Options yv_opts = Options::from_env();
        assert(yv_opts.torch_backend == "cpu");
    }

    // UV_PIP_SYSTEM_PYTHON
    {
        ScopedEnv pip_sys("UV_PIP_SYSTEM_PYTHON", "true");
        Options pip_env = Options::from_env_pip();
        assert(pip_env.pip.has_value() && pip_env.pip->system == true);
    }

    // Неверная булева переменная бросает InvalidEnvironmentVariable
    {
        ScopedEnv bad("UV_PREVIEW", "maybe");
        bool threw = false;
        try {
            (void)Options::from_env();
        } catch (const yv::statics::InvalidEnvironmentVariable&) {
            threw = true;
        }
        assert(threw);
    }
    std::cout << "  PASS: env var overrides" << std::endl;
}

void test_invalid_enum_warnings() {
    Options fs;
    fs.index_strategy = "not-a-strategy";
    fs.link_mode = "teleport";
    auto resolved = ResolvedSettings::combine(Options{}, Options{}, fs);
    bool has_strategy_warn = false;
    bool has_link_warn = false;
    for (const auto& w : resolved.warnings) {
        if (w.find("index-strategy") != std::string::npos) has_strategy_warn = true;
        if (w.find("link-mode") != std::string::npos) has_link_warn = true;
    }
    assert(has_strategy_warn);
    assert(has_link_warn);
    std::cout << "  PASS: invalid enum warnings" << std::endl;
}

int main() {
    std::cout << "=== Settings Test Suite ===" << std::endl;
    test_defaults();
    test_modify();
    test_uv_toml_parse();
    test_pyproject_parse();
    test_combine_precedence();
    test_discover_and_files();
    test_env_overrides();
    test_invalid_enum_warnings();
    std::cout << "=== ALL TESTS PASSED ===" << std::endl;
    return 0;
}
