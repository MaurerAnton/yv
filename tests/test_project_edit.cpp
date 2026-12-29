#include "yv/project_edit.hpp"

#include <toml.hpp>

#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

using namespace yv::project_edit;

namespace {

/// Проверить, что результат парсится как валидный TOML через toml11.
::toml::value parse_ok(std::string_view toml_text) {
    return ::toml::parse_str(std::string(toml_text));
}

} // namespace

void test_preserve_comments_and_add_dependency() {
    std::string raw =
        "# Комментарий вверху\n"
        "    \n"
        "[project]\n"
        "name = \"demo\"  # имя проекта\n"
        "version = \"0.1.0\"\n"
        "requires-python = \">=3.10\"\n"
        "\n"
        "dependencies = [\n"
        "    # главные зависимости\n"
        "    'requests>=2.0',\n"
        "    'rich',\n"
        "]\n"
        "\n"
        "[build-system]\n"
        "requires = [\"hatchling\"]\n";

    auto mut = PyProjectTomlMut::from_toml(raw);
    auto edit = mut.add_dependency("click>=8.1", "click", true);
    assert(edit.is_add());
    assert(edit.index == 2);

    std::string out = mut.to_string();
    // Комментарии, пустые строки и порядок секций сохранены.
    assert(out.find("# Комментарий вверху") != std::string::npos);
    assert(out.find("name = \"demo\"  # имя проекта") != std::string::npos);
    assert(out.find("# главные зависимости") != std::string::npos);
    assert(out.find("[project]") < out.find("[build-system]"));

    // Проверяем через toml11, что зависимости корректны.
    auto parsed = parse_ok(out);
    const auto& deps = parsed.at("project").at("dependencies").as_array();
    assert(deps.size() == 3);
    assert(deps[2].as_string() == "click>=8.1");

    // Обновление существующей зависимости (upgrade_existing = true).
    auto upd = mut.add_dependency("Requests>=2.31", "requests", true);
    assert(upd.is_update());
    assert(upd.index == 0);
    auto parsed2 = parse_ok(mut.to_string());
    assert(parsed2.at("project").at("dependencies").as_array()[0].as_string() ==
           "Requests>=2.31");
    assert(mut.to_string().find("# главные зависимости") != std::string::npos);

    // upgrade_existing = false оставляет старую версию.
    auto no_upd = mut.add_dependency("requests>=99.0", "requests", false);
    assert(no_upd.is_update());
    assert(parse_ok(mut.to_string()).at("project").at("dependencies").as_array()[0].as_string() ==
           "Requests>=2.31");

    // Удаление зависимости по нормализованному имени.
    bool removed = mut.remove_dependency("Rich");
    assert(removed);
    auto parsed3 = parse_ok(mut.to_string());
    assert(parsed3.at("project").at("dependencies").as_array().size() == 2);
    assert(!mut.remove_dependency("does-not-exist"));

    std::cout << "  PASS: preserve comments & add/update/remove dependency" << std::endl;
}

void test_inline_array_and_single_line() {
    std::string raw =
        "[project]\n"
        "name = \"inline\"\n"
        "dependencies = [\"a\", \"b\"]  # inline comment\n";

    auto mut = PyProjectTomlMut::from_toml(raw);
    auto e1 = mut.add_dependency("c>=1.0");
    assert(e1.is_add() && e1.index == 2);
    // Inline-комментарий за массивом сохранён.
    assert(mut.to_string().find("# inline comment") != std::string::npos);
    auto parsed = parse_ok(mut.to_string());
    const auto& arr = parsed.at("project").at("dependencies").as_array();
    assert(arr.size() == 3 && arr[2].as_string() == "c>=1.0");

    assert(mut.remove_dependency("b"));
    auto parsed2 = parse_ok(mut.to_string());
    const auto& arr2 = parsed2.at("project").at("dependencies").as_array();
    assert(arr2.size() == 2 && arr2[0].as_string() == "a" && arr2[1].as_string() == "c>=1.0");

    // Удаление последнего оставшегося элемента в inline-массиве.
    assert(mut.remove_dependency("a"));
    assert(mut.remove_dependency("c"));
    auto parsed3 = parse_ok(mut.to_string());
    assert(parsed3.at("project").at("dependencies").as_array().empty());

    std::cout << "  PASS: inline array editing & trailing comment" << std::endl;
}

void test_optional_and_dependency_groups() {
    std::string raw =
        "[project]\n"
        "name = \"opts\"\n"
        "version = \"1.0.0\"\n"
        "\n"
        "[project.optional-dependencies]\n"
        "test = [\n"
        "    'pytest>=7',\n"
        "]\n"
        "\n"
        "[dependency-groups]\n"
        "dev = [\n"
        "    'ruff',\n"
        "]\n";

    auto mut = PyProjectTomlMut::from_toml(raw);

    // Опциональные зависимости: обновление существующих и новая extra-группа.
    auto e_opt = mut.add_optional_dependency("test", "pytest>=8.0", "pytest", true);
    assert(e_opt.is_update() && e_opt.index == 0);
    auto e_new_opt = mut.add_optional_dependency("Docs", "sphinx>=7");
    assert(e_new_opt.is_add() && e_new_opt.index == 0);

    auto p = parse_ok(mut.to_string());
    assert(p.at("project").at("optional-dependencies").at("test").as_array()[0].as_string() ==
           "pytest>=8.0");
    assert(p.at("project").at("optional-dependencies").at("docs").as_array()[0].as_string() ==
           "sphinx>=7");

    assert(mut.remove_optional_dependency("test", "pytest"));
    assert(mut.remove_optional_dependency("docs", "sphinx"));

    // PEP 735 dependency-groups и dev-зависимости.
    auto e_dev = mut.add_dev_dependency("mypy>=1.10");
    assert(e_dev.is_add() && e_dev.index == 1);
    auto p2 = parse_ok(mut.to_string());
    const auto& dev_arr = p2.at("dependency-groups").at("dev").as_array();
    assert(dev_arr.size() == 2 && dev_arr[0].as_string() == "ruff" &&
           dev_arr[1].as_string() == "mypy>=1.10");

    assert(mut.remove_dev_dependency("ruff"));
    assert(mut.remove_dependency_group_requirement("dev", "mypy"));
    auto p3 = parse_ok(mut.to_string());
    assert(p3.at("dependency-groups").at("dev").as_array().empty());

    std::cout << "  PASS: optional-dependencies & PEP 735 dependency-groups" << std::endl;
}

void test_sources_version_requires_python_workspace() {
    // Документ без секций tool.uv и без requires-python/version.
    std::string raw =
        "# minimal pyproject\n"
        "[project]\n"
        "name = \"minimal\"\n";

    auto mut = PyProjectTomlMut::from_toml(raw);
    mut.set_version("2.0.0");
    mut.set_requires_python(">=3.11");
    mut.add_source("my-pkg", "{ path = \"../my-pkg\", editable = true }");
    mut.add_workspace_member("packages/*");

    std::string out = mut.to_string();
    auto p = parse_ok(out);
    assert(p.at("project").at("version").as_string() == "2.0.0");
    assert(p.at("project").at("requires-python").as_string() == ">=3.11");
    assert(p.at("tool").at("uv").at("sources").as_table().count("my-pkg") == 1);
    const auto& members = p.at("tool").at("uv").at("workspace").at("members").as_array();
    assert(members.size() == 1 && members[0].as_string() == "packages/*");

    // Повторное добавление того же workspace-члена не дублирует.
    mut.add_workspace_member("packages/*");
    auto p2 = parse_ok(mut.to_string());
    assert(p2.at("tool").at("uv").at("workspace").at("members").as_array().size() == 1);

    // Обновление существующего источника и его удаление.
    mut.add_source("my_pkg", "{ path = \"../other\" }");
    auto p3 = parse_ok(mut.to_string());
    assert(p3.at("tool").at("uv").at("sources").at("my-pkg").at("path").as_string() == "../other");

    assert(mut.remove_source("MY_PKG"));
    assert(!mut.remove_source("MY_PKG"));
    auto p4 = parse_ok(mut.to_string());
    assert(p4.at("tool").at("uv").at("sources").as_table().count("my-pkg") == 0);

    // Комментарий вверху сохранён.
    assert(mut.to_string().find("# minimal pyproject") != std::string::npos);
    std::cout << "  PASS: sources/version/requires-python/workspace" << std::endl;
}

void test_crlf_and_inline_table_and_missing_sections() {
    // CRLF-документ с однострочным массивом: новый элемент добавляется и валиден как TOML.
    std::string raw_crlf =
        "[project]\r\n"
        "name = \"crlf\"\r\n"
        "\r\n"
        "[project.optional-dependencies]\r\n"
        "cli = [\"click\"]\r\n";

    auto mut_crlf = PyProjectTomlMut::from_toml(raw_crlf);
    auto e = mut_crlf.add_optional_dependency("cli", "rich");
    assert(e.is_add());
    std::string out_crlf = mut_crlf.to_string();
    auto p = parse_ok(out_crlf);
    const auto& cli = p.at("project").at("optional-dependencies").at("cli").as_array();
    assert(cli.size() == 2 && cli[0].as_string() == "click" && cli[1].as_string() == "rich");
    // CRLF-переносы сохраняются.
    assert(out_crlf.find("\r\n") != std::string::npos);

    // Пустой документ: создание секций и ключей с нуля.
    auto mut_empty = PyProjectTomlMut::from_toml("");
    mut_empty.add_dependency("numpy>=2.0");
    mut_empty.add_dev_dependency("pytest");
    auto p_empty = parse_ok(mut_empty.to_string());
    assert(p_empty.at("project").at("dependencies").as_array()[0].as_string() == "numpy>=2.0");
    assert(p_empty.at("dependency-groups").at("dev").as_array()[0].as_string() == "pytest");

    // Script-целевой режим: работает с корневой таблицей.
    std::string script_raw = "dependencies = ['requests']\n";
    auto mut_script = PyProjectTomlMut::from_toml(
        script_raw, DependencyTarget::Script);
    mut_script.add_dependency("rich");
    auto p_script = parse_ok(mut_script.to_string());
    assert(p_script.at("dependencies").as_array().size() == 2);
    assert(p_script.at("dependencies").as_array()[1].as_string() == "rich");

    std::cout << "  PASS: CRLF, inline table, empty doc, Script target" << std::endl;
}

void test_ambiguous_duplicate_and_write_atomic() {
    std::string raw =
        "[project]\n"
        "name = \"ambig\"\n"
        "dependencies = [\n"
        "    'foo>=1.0',\n"
        "    'foo>=2.0',\n"
        "]\n";
    auto mut = PyProjectTomlMut::from_toml(raw);
    bool threw = false;
    try {
        mut.add_dependency("foo>=3.0", "foo", true);
    } catch (const ProjectEditError& err) {
        threw = true;
        assert(err.kind == ProjectEditErrorKind::Ambiguous);
        assert(err.requirements.size() == 2);
    }
    assert(threw);

    // Некорректный TOML отклоняется в from_toml.
    bool parse_threw = false;
    try {
        (void)PyProjectTomlMut::from_toml("[project\nname = \"broken\"");
    } catch (const ProjectEditError& err) {
        parse_threw = true;
        assert(err.kind == ProjectEditErrorKind::Parse);
    }
    assert(parse_threw);

    // Атомарная запись на диск + roundtrip через toml11.
    auto tmp = std::filesystem::temp_directory_path() / "yv_test_pyproject.toml";
    std::filesystem::remove(tmp);
    auto mut_ok = PyProjectTomlMut::from_toml("[project]\nname = \"disk\"\n");
    mut_ok.add_dependency("httpx>=0.27");
    mut_ok.write_atomic(tmp);

    std::ifstream in(tmp);
    std::string disk_content((std::istreambuf_iterator<char>(in)),
                             std::istreambuf_iterator<char>());
    auto p_disk = parse_ok(disk_content);
    assert(p_disk.at("project").at("dependencies").as_array()[0].as_string() == "httpx>=0.27");
    std::filesystem::remove(tmp);

    std::cout << "  PASS: ambiguous error, invalid TOML, write_atomic roundtrip" << std::endl;
}

int main() {
    std::cout << "=== Project Edit Test Suite ===" << std::endl;
    test_preserve_comments_and_add_dependency();
    test_inline_array_and_single_line();
    test_optional_and_dependency_groups();
    test_sources_version_requires_python_workspace();
    test_crlf_and_inline_table_and_missing_sections();
    test_ambiguous_duplicate_and_write_atomic();
    std::cout << "=== ALL TESTS PASSED ===" << std::endl;
    return 0;
}
