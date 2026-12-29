// Модульные тесты для yv-tool (порт uv-tool 0.14.0).
#include "yv/tool.hpp"

#include <cassert>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

using namespace yv::tool;
namespace fs = std::filesystem;

namespace {

int g_failures = 0;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            std::cerr << "FAIL [" << __FILE__ << ":" << __LINE__ << "] "     \
                      << #cond << std::endl;                                 \
            ++g_failures;                                                    \
        }                                                                    \
    } while (0)

#define CHECK_EQ(a, b)                                                       \
    do {                                                                     \
        auto _va = (a);                                                      \
        auto _vb = (b);                                                      \
        if (!(_va == _vb)) {                                                 \
            std::cerr << "FAIL [" << __FILE__ << ":" << __LINE__ << "] "     \
                      << #a << " != " << #b << std::endl;                    \
            ++g_failures;                                                    \
        }                                                                    \
    } while (0)

/// Создать временную директорию с уникальным именем и автоудалением.
struct TempDir {
    fs::path path;
    TempDir() {
        auto base = fs::temp_directory_path();
        path = base / ("yv-tool-test-" + std::to_string(std::rand()) + "-" +
                       std::to_string(reinterpret_cast<std::uintptr_t>(this)));
        fs::create_directories(path);
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

void test_tool_entrypoint_and_toml_roundtrip() {
    auto ep1 = ToolEntrypoint::create("ruff", "/venv/bin/ruff", "ruff==0.8.0");
    auto ep2 = ToolEntrypoint("mypy", "/venv/bin/mypy", "mypy>=1.0");
    CHECK_EQ(ep1.name, "ruff");
    CHECK_EQ(ep1.from.value_or(""), "ruff==0.8.0");
    CHECK(ep1.to_string().find("ruff (") == 0);
    CHECK_EQ(ep2.name, "mypy");

    // Сортировка точек входа в ToolSpec::create.
    auto spec = ToolSpec::create({"ruff==0.8.0", "click"}, {"click<9"}, {}, {"pytest"},
                                 {"setuptools>=61"}, ">=3.11", {ep1, ep2});
    CHECK_EQ(spec.entrypoints.size(), 2u);
    CHECK_EQ(spec.entrypoints[0].name, "mypy");
    CHECK_EQ(spec.entrypoints[1].name, "ruff");

    ToolOptions opts;
    opts.no_build = true;
    opts.all_extras = true;
    opts.index_url = "https://pypi.org/simple";
    CHECK(!opts.is_default());
    spec.options = opts;

    ToolReceipt receipt = ToolReceipt::from_tool(spec);
    std::string toml = receipt.to_toml();

    // Проверяем ключевые секции TOML.
    CHECK(toml.find("[tool]") != std::string::npos);
    CHECK(toml.find("requirements = [") != std::string::npos);
    CHECK(toml.find("ruff==0.8.0") != std::string::npos);
    CHECK(toml.find("build-constraint-dependencies") != std::string::npos);
    CHECK(toml.find("python = \">=3.11\"") != std::string::npos);
    CHECK(toml.find("entrypoints = [") != std::string::npos);
    CHECK(toml.find("install-path = ") != std::string::npos);
    CHECK(toml.find("[tool.options]") != std::string::npos);
    CHECK(toml.find("no-build = true") != std::string::npos);
    CHECK(toml.find("all-extras = true") != std::string::npos);
    CHECK(toml.find("index-url = \"https://pypi.org/simple\"") != std::string::npos);

    // Roundtrip парсинга.
    ToolReceipt parsed = ToolReceipt::from_string(toml);
    CHECK_EQ(parsed.tool.requirements, spec.requirements);
    CHECK_EQ(parsed.tool.constraints, spec.constraints);
    CHECK_EQ(parsed.tool.excludes, spec.excludes);
    CHECK_EQ(parsed.tool.build_constraints, spec.build_constraints);
    CHECK_EQ(parsed.tool.python, spec.python);
    CHECK_EQ(parsed.tool.entrypoints.size(), spec.entrypoints.size());
    CHECK_EQ(parsed.tool.entrypoints[0].name, spec.entrypoints[0].name);
    CHECK_EQ(parsed.tool.entrypoints[0].install_path, spec.entrypoints[0].install_path);
    CHECK_EQ(parsed.tool.entrypoints[0].from, spec.entrypoints[0].from);
    CHECK(parsed.tool.options.no_build);
    CHECK(parsed.tool.options.all_extras);
    CHECK_EQ(parsed.tool.options.index_url.value_or(""), "https://pypi.org/simple");

    // Ошибка при некорректном TOML или отсутствии [tool].
    bool threw = false;
    try {
        (void)ToolReceipt::from_string("[other]\nfoo = 1\n");
    } catch (const ReceiptError& e) {
        threw = (e.kind() == ReceiptError::Kind::Parse);
    }
    CHECK(threw);
}

void test_installed_tools_lifecycle() {
    TempDir tmp;
    auto root = tmp.path / "tools";
    InstalledTools tools = InstalledTools::from_path(root).init();

    CHECK(fs::exists(root));
    CHECK(fs::exists(root / ".gitignore"));

    // Добавление receipt для двух инструментов.
    ToolEntrypoint ep("ruff", root / "ruff" / "bin" / "ruff", "ruff==0.8.0");
    auto spec_ruff = ToolSpec::create({"ruff==0.8.0"}, {}, {}, {}, {}, "3.12", {ep});
    yv::PackageName pkg_ruff = yv::PackageName::parse("ruff");
    tools.add_tool_receipt(pkg_ruff, spec_ruff);

    ToolEntrypoint ep2("mypy", root / "mypy" / "bin" / "mypy", "mypy==1.10");
    auto spec_mypy = ToolSpec::create({"mypy==1.10"}, {}, {}, {}, {}, "3.12", {ep2});
    yv::PackageName pkg_mypy = yv::PackageName::parse("mypy");
    tools.add_tool_receipt(pkg_mypy, ToolReceipt::from_tool(spec_mypy));

    CHECK(fs::exists(tools.tool_dir(pkg_ruff) / "uv-receipt.toml"));

    // Список всех инструментов (отсортирован по имени: mypy, ruff).
    auto listed = tools.tools();
    CHECK_EQ(listed.size(), 2u);
    CHECK_EQ(listed[0].first.as_str(), "mypy");
    CHECK(std::holds_alternative<Tool>(listed[0].second));
    CHECK_EQ(listed[1].first.as_str(), "ruff");
    CHECK(std::holds_alternative<Tool>(listed[1].second));

    // Получение отдельного инструмента.
    auto got = tools.get_tool(pkg_ruff);
    CHECK(got.has_value());
    CHECK_EQ(got->name, "ruff");
    CHECK_EQ(got->requirements().size(), 1u);
    CHECK_EQ(got->requirements()[0], "ruff==0.8.0");
    CHECK(got->is_valid());

    // Отсутствующий инструмент возвращает nullopt.
    auto missing = tools.get_tool(yv::PackageName::parse("nonexistent"));
    CHECK(!missing.has_value());

    // Каталог с невалидным именем и каталог без receipt обрабатываются корректно.
    fs::create_directories(root / "bad__name!!");
    fs::create_directories(root / "broken_tool");
    auto listed2 = tools.tools();
    CHECK_EQ(listed2.size(), 3u); // bad__name!! пропущен, broken_tool включён с ошибкой
    bool found_broken = false;
    for (const auto& [pkg, val] : listed2) {
        if (pkg.as_str() == "broken-tool" || pkg.as_str() == "broken_tool") {
            if (std::holds_alternative<std::string>(val)) {
                found_broken = true;
                CHECK(std::get<std::string>(val).find("Missing uv-receipt.toml") !=
                      std::string::npos);
            }
        }
    }
    CHECK(found_broken);

    // Блокировка каталога инструментов.
    {
        auto lock = tools.lock();
        CHECK(lock.is_locked());
    }

    // Удаление окружения одного инструмента не трогает второй.
    tools.remove_environment(pkg_ruff);
    CHECK(!fs::exists(tools.tool_dir(pkg_ruff)));
    CHECK(tools.get_tool(pkg_mypy).has_value());
}

void test_entrypoint_install_remove_and_conflicts() {
    TempDir tmp;
    auto root = tmp.path / "tools";
    auto bin = tmp.path / "bin";
    auto venv_scripts = tmp.path / "venv" / "bin";
    fs::create_directories(venv_scripts);
    fs::create_directories(bin);

    // Создаём целевые скрипты окружения.
    auto script_a = venv_scripts / "mycli";
    auto script_b = venv_scripts / "othercli";
    {
        std::ofstream out(script_a);
        out << "#!/usr/bin/env python\n";
    }
    {
        std::ofstream out(script_b);
        out << "#!/usr/bin/env python\n";
    }

    InstalledTools tools = InstalledTools::from_path(root).init();
    std::vector<ToolEntrypoint> eps = {
        ToolEntrypoint("mycli", script_a, "mycli==1.0"),
    };

    // Первичная установка симлинка.
    auto r1 = tools.install_entrypoints("venv", bin, eps, false);
    CHECK(r1.ok());
    CHECK_EQ(r1.installed.size(), 1u);
    CHECK(fs::is_symlink(bin / "mycli"));
    CHECK_EQ(fs::read_symlink(bin / "mycli"), script_a);

    // Повторная установка на ту же цель не является конфликтом.
    auto r2 = tools.install_entrypoints("venv", bin, eps, false);
    CHECK(r2.ok());

    // Конфликт с другим существующим исполняемым файлом без --force.
    std::vector<ToolEntrypoint> eps_conflict = {
        ToolEntrypoint("othercli", script_b, "othercli==2.0"),
    };
    {
        std::ofstream out(bin / "othercli");
        out << "foreign executable\n";
    }
    auto r3 = tools.install_entrypoints("venv2", bin, eps_conflict, false);
    CHECK(!r3.ok());
    CHECK_EQ(r3.conflicts.size(), 1u);
    CHECK_EQ(r3.installed.size(), 0u);

    // С --force конфликт перезаписывается симлинком.
    auto r4 = tools.install_entrypoints("venv2", bin, eps_conflict, true);
    CHECK(r4.ok());
    CHECK_EQ(r4.installed.size(), 1u);
    CHECK(fs::is_symlink(bin / "othercli"));
    CHECK_EQ(fs::read_symlink(bin / "othercli"), script_b);

    // Удаление симлинка точки входа.
    auto removed = tools.remove_entrypoints(eps);
    CHECK_EQ(removed.size(), 1u);
    CHECK(!fs::exists(bin / "mycli"));

    // Список исполняемых файлов инструментов.
    Tool t;
    t.name = "mycli";
    t.entrypoints = eps;
    auto exes = list_tool_executables({t}, bin);
    CHECK_EQ(exes.size(), 1u);
    CHECK_EQ(exes[0].name, "mycli");
    CHECK_EQ(exes[0].executable_path, bin / "mycli");
}

void test_shell_path_update() {
    TempDir tmp;
    auto fake_home = tmp.path / "home";
    fs::create_directories(fake_home);
    const char* old_home = std::getenv("HOME");
    std::string old_home_str = old_home ? old_home : "";
    setenv("HOME", fake_home.c_str(), 1);

    auto bin = fake_home / ".local" / "bin";
    auto res = update_shell_path(bin, yv::shell::Shell::Bash);
    CHECK(res.shell.has_value());
    CHECK(res.shell.value() == yv::shell::Shell::Bash);
    CHECK(res.command.has_value());
    CHECK(res.command->find(".local/bin") != std::string::npos);
    CHECK(!res.modified_files.empty());

    // Повторный вызов не должен дублировать команду в файле конфигурации.
    auto res2 = update_shell_path(bin, yv::shell::Shell::Bash);
    CHECK(res2.update == yv::shell::ConfigurationUpdate::Unchanged);

    if (!old_home_str.empty()) {
        setenv("HOME", old_home_str.c_str(), 1);
    } else {
        unsetenv("HOME");
    }
}

} // namespace

int main() {
    test_tool_entrypoint_and_toml_roundtrip();
    test_installed_tools_lifecycle();
    test_entrypoint_install_remove_and_conflicts();
    test_shell_path_update();

    if (g_failures == 0) {
        std::cout << "All yv-tool tests passed.\n";
        return 0;
    }
    std::cerr << g_failures << " test(s) failed.\n";
    return 1;
}
