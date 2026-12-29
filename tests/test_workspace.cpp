// Тесты yv-workspace (паритет с uv-workspace)
#include "yv/workspace.hpp"

#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

using namespace yv::workspace;
using yv::ExtraName;
using yv::GroupName;
using yv::PackageName;

static void write_text(const std::filesystem::path& path, const std::string& content) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary);
    assert(out.is_open());
    out << content;
}

// 1. Обратная совместимость: ProjectConfig / WorkspaceMember / find_root / load
static void test_legacy_compat() {
    std::string toml = R"(
[project]
name = "my-package"
version = "1.0.0"
requires-python = ">=3.10"
dependencies = ["numpy>=1.20", "scipy"]

[optional-dependencies]
dev = ["pytest>=8"]

[build-system]
requires = ["hatchling"]
build-backend = "hatchling.build"
)";
    auto cfg = ProjectConfig::from_toml(toml);
    assert(cfg.name() == "my-package");
    assert(cfg.version() == "1.0.0");
    assert(cfg.python_requires() == ">=3.10");
    assert(cfg.dependencies().size() == 2);
    assert(cfg.optional_dependencies("dev").size() == 1);
    assert(cfg.build_backend() == "hatchling.build");
    assert(ProjectConfig::from_toml("").name().empty());

    WorkspaceMember m;
    m.name = "my-lib";
    m.root = "libs/my-lib";
    m.dependencies = {"numpy", "scipy"};
    m.dev_dependencies = {"pytest"};
    assert(m.name == "my-lib" && m.dependencies.size() == 2);

    auto tmp = std::filesystem::temp_directory_path() / "yv-test-ws-legacy";
    std::filesystem::remove_all(tmp);
    write_text(tmp / "pyproject.toml",
               "[tool.yv.workspace]\nmembers = [\"packages/*\"]\n[project]\nname = \"root\"\n");
    write_text(tmp / "packages" / "pkg1" / "pyproject.toml",
               "[project]\nname = \"pkg1\"\nversion = \"0.1.0\"\n");
    auto root = Workspace::find_root(tmp / "packages" / "pkg1");
    assert(root.has_value() && *root == std::filesystem::canonical(tmp));
    auto loaded = Workspace::load(tmp);
    assert(loaded.has_value() && loaded->find_member("pkg1") != nullptr);
    std::filesystem::remove_all(tmp);
    std::cout << "  PASS: legacy compat\n";
}

// 2. Полный разбор PyProjectToml ([project], [build-system], [tool.uv])
static void test_pyproject_full_parse() {
    std::string toml = R"(
[build-system]
requires = ["hatchling>=1.20"]
build-backend = "hatchling.build"
backend-path = ["src"]

[project]
name = "my-app"
version = "2.1.0"
description = "Demo package"
readme = { file = "README.md", content-type = "text/markdown" }
requires-python = ">=3.11"
license = "MIT OR Apache-2.0"
keywords = ["demo", "python"]
classifiers = ["Programming Language :: Python :: 3"]
authors = [{ name = "Alice", email = "alice@example.com" }]
maintainers = [{ name = "Bob" }]
dependencies = ["requests>=2.31"]

[project.urls]
Homepage = "https://example.com"

[project.scripts]
my-cli = "my_app.cli:main"

[project.gui-scripts]
my-gui = "my_app.gui:main"

[project.entry-points."my.plugins"]
custom = "my_app.plugin:Plugin"

[project.optional-dependencies]
extra1 = ["pydantic>=2.0"]

[tool.uv]
managed = true
package = true
default-groups = ["dev", "test"]
dev-dependencies = ["pytest>=8", "ruff"]
constraint-dependencies = ["urllib3<2"]
override-dependencies = ["foo==1.0"]
index-strategy = "unsafe-best-match"
extra-index-url = "https://pypi.org/simple"
find-links = ["https://example.com/wheels"]
prerelease = "allow"
resolution = "highest"
fork-strategy = "fewest"
exclude-newer = "2025-01-01T00:00:00Z"
no-binary = ["numpy"]
no-build = ["scipy"]
no-build-isolation = true
no-build-isolation-package = ["my-app"]
compile-bytecode = true
link-mode = "copy"
python-preference = "managed"
environments = ["sys_platform == 'linux'"]
required-environments = ["sys_platform == 'win32'"]
publish-url = "https://upload.pypi.org/legacy/"

[[tool.uv.index]]
name = "pytorch"
url = "https://download.pytorch.org/whl/cpu"
explicit = true

[tool.uv.sources]
requests = { git = "https://github.com/psf/requests", tag = "v2.31.0", subdirectory = "pkg" }
my-app = { workspace = true, editable = true }
pydantic = { index = "pytorch" }

[tool.uv.build-backend]
module-name = "my_app"
module-root = "src"
source-include = ["src/**/*.py"]
)";
    auto py = PyProjectToml::from_toml_str(toml, "pyproject.toml");
    assert(py.project.has_value());
    const auto& p = *py.project;
    assert(p.name.raw() == "my-app" && p.name.normalized() == "my-app");
    assert(p.version == "2.1.0" && p.description == "Demo package");
    assert(p.requires_python == ">=3.11");
    assert(p.readme.has_value() && p.readme->path == "README.md");
    assert(p.license.has_value() && p.license->kind == License::Kind::Spdx);
    assert(License::is_valid_spdx(p.license->value));
    assert(p.authors.size() == 1 && p.authors[0].email == "alice@example.com");
    assert(p.maintainers.size() == 1 && p.maintainers[0].name == "Bob");
    assert(p.scripts.at("my-cli") == "my_app.cli:main");
    assert(p.gui_scripts.at("my-gui") == "my_app.gui:main");
    assert(p.entry_points.size() == 1 && p.optional_dependencies.size() == 1);

    assert(py.build_system.has_value() && py.build_system->requires_.size() == 1);
    assert(py.build_system->build_backend == "hatchling.build");
    assert(py.build_system->backend_path.has_value());
    assert(py.is_package(true) && py.has_scripts());

    assert(py.tool_uv.has_value());
    const auto& uv = *py.tool_uv;
    assert(uv.managed == true && uv.package == true);
    assert(uv.default_groups.has_value() && uv.default_groups->is_list());
    assert(uv.default_groups->groups().size() == 2);
    assert(uv.dev_dependencies->size() == 2);
    assert(uv.constraint_dependencies->size() == 1 && uv.override_dependencies->size() == 1);
    assert(uv.index_strategy == "unsafe-best-match");
    assert(uv.index.size() == 1 && uv.index[0].name == "pytorch" && uv.index[0].explicit_index);
    assert(uv.extra_index_url.has_value() && uv.find_links.size() == 1);
    assert(uv.prerelease == "allow" && uv.resolution == "highest" && uv.fork_strategy == "fewest");
    assert(uv.no_binary.size() == 1 && uv.no_build.size() == 1);
    assert(uv.no_build_isolation == true && uv.no_build_isolation_package.size() == 1);
    assert(uv.compile_bytecode == true && uv.link_mode == "copy" && uv.python_preference == "managed");
    assert(uv.environments.size() == 1 && uv.required_environments.size() == 1);
    assert(uv.publish_url == "https://upload.pypi.org/legacy/");
    assert(uv.sources.size() == 3);
    assert(uv.sources.at(PackageName::parse("requests"))[0].kind == Source::Kind::Git);
    assert(uv.sources.at(PackageName::parse("requests"))[0].tag == "v2.31.0");
    assert(uv.sources.at(PackageName::parse("my-app"))[0].kind == Source::Kind::Workspace);
    assert(uv.sources.at(PackageName::parse("pydantic"))[0].kind == Source::Kind::Registry);
    assert(uv.build_backend.has_value() && uv.build_backend->module_name == "my_app");

    // Валидация: отсутствие name/version, dynamic version, имена и резерв
    bool threw_name = false, threw_ver = false;
    try { PyProjectToml::from_toml_str("[project]\nversion = \"1.0\"\n"); }
    catch (const PyprojectTomlError& e) { threw_name = (e.kind == PyprojectTomlError::Kind::MissingName); }
    try { PyProjectToml::from_toml_str("[project]\nname = \"x\"\n"); }
    catch (const PyprojectTomlError& e) { threw_ver = (e.kind == PyprojectTomlError::Kind::MissingVersion); }
    assert(threw_name && threw_ver);
    auto dyn = PyProjectToml::from_toml_str("[project]\nname = \"x\"\ndynamic = [\"version\"]\n");
    assert(dyn.project.has_value() && !dyn.project->version.has_value());
    assert(ProjectName::parse("My_Pkg.Name").normalized() == "my-pkg-name");
    assert(ProjectName::parse("uv").is_reserved() && ProjectName::parse("pip").is_reserved());
    std::cout << "  PASS: pyproject full parse\n";
}

// 3. PEP 735 dependency-groups: транзитив, цикл, отсутствующая группа, маркеры
static void test_dependency_groups() {
    std::string toml = R"(
[project]
name = "demo"
version = "0.1.0"
dependencies = ["requests>=2.0"]

[project.optional-dependencies]
fast = ["orjson>=3.0"]

[dependency-groups]
test = ["pytest>=8", "coverage"]
dev = ["ruff", { include-group = "test" }]
all = [{ include-group = "dev" }, "mypy"]
)";
    auto py = PyProjectToml::from_toml_str(toml);
    std::map<GroupName, std::string> settings_rp;
    settings_rp.emplace(GroupName::parse("test"), ">=3.10");
    auto flat = FlatDependencyGroups::from_pyproject_toml(
        "pyproject.toml", *py.dependency_groups, py.project->name.as_package_name(),
        std::nullopt, settings_rp);
    const auto* dev = flat.get(GroupName::parse("dev"));
    assert(dev != nullptr && dev->requirements.size() == 3);
    const auto* all = flat.get(GroupName::parse("all"));
    assert(all != nullptr && all->requirements.size() == 4 && all->requires_python.has_value());

    auto tmp = std::filesystem::temp_directory_path() / "yv-test-dg-proj";
    std::filesystem::remove_all(tmp);
    write_text(tmp / "pyproject.toml", toml);
    auto reqs = Project::discover(tmp).requirements(
        {ExtraName::parse("fast")}, {GroupName::parse("dev")});
    assert(reqs.size() == 5); // 1 базовая + 1 extra + 3 из dev (включая test)
    std::filesystem::remove_all(tmp);

    auto cyc = PyProjectToml::from_toml_str(
        "[project]\nname = \"cyc\"\nversion = \"0.1.0\"\n"
        "[dependency-groups]\na = [{include-group = \"b\"}]\nb = [{include-group = \"a\"}]\n");
    bool threw_cycle = false;
    try {
        FlatDependencyGroups::from_pyproject_toml(
            "pyproject.toml", *cyc.dependency_groups, cyc.project->name.as_package_name());
    } catch (const DependencyGroupError& e) {
        threw_cycle = (e.kind == DependencyGroupError::Kind::DependencyGroupCycle);
    }
    assert(threw_cycle);

    auto miss = PyProjectToml::from_toml_str(
        "[project]\nname = \"miss\"\nversion = \"0.1.0\"\n"
        "[dependency-groups]\na = [{include-group = \"nope\"}]\n");
    bool threw_missing = false;
    try {
        FlatDependencyGroups::from_pyproject_toml(
            "pyproject.toml", *miss.dependency_groups, miss.project->name.as_package_name());
    } catch (const DependencyGroupError& e) {
        threw_missing = (e.kind == DependencyGroupError::Kind::GroupNotFound);
    }
    assert(threw_missing);
    std::cout << "  PASS: dependency groups\n";
}

// 4. Workspace discovery: members/exclude globs, виртуальный корень, ошибка вложенности
static void test_workspace_discovery() {
    auto tmp = std::filesystem::temp_directory_path() / "yv-test-ws-full";
    std::filesystem::remove_all(tmp);
    write_text(tmp / "pyproject.toml", R"(
[tool.uv.workspace]
members = ["packages/*"]
exclude = ["packages/ignored"]

[dependency-groups]
dev = ["pytest"]

[tool.uv]
default-groups = ["dev"]
)");
    write_text(tmp / "packages" / "alpha" / "pyproject.toml",
               "[project]\nname = \"alpha\"\nversion = \"1.0.0\"\n");
    write_text(tmp / "packages" / "beta" / "pyproject.toml",
               "[project]\nname = \"beta\"\nversion = \"2.0.0\"\n");
    write_text(tmp / "packages" / "ignored" / "pyproject.toml",
               "[project]\nname = \"ignored\"\nversion = \"0.1.0\"\n");

    auto pw = ProjectWorkspace::discover(tmp / "packages" / "alpha");
    assert(pw.is_virtual());
    const auto& ws = pw.workspace();
    assert(ws.is_virtual() && ws.packages().size() == 2);
    assert(ws.find_package("alpha") != nullptr && ws.find_package("beta") != nullptr);
    assert(ws.find_package("ignored") == nullptr && ws.exclude_patterns().size() == 1);
    assert(ws.lockfile_path().filename() == "yv.lock" && ws.manifests().size() == 2);

    Project alpha_proj = Project::discover(tmp / "packages" / "alpha");
    assert(alpha_proj.name() == "alpha" && alpha_proj.current_project_name().as_str() == "alpha");
    assert(alpha_proj.member_members().size() == 2 && alpha_proj.workspace().root() == tmp);
    assert(Project::find(tmp / "packages" / "beta").name() == "beta");

    write_text(tmp / "packages" / "nested" / "pyproject.toml", R"(
[project]
name = "nested"
version = "0.1.0"
[tool.uv.workspace]
members = []
)");
    bool threw_nested = false;
    try { Workspace::discover(tmp); }
    catch (const WorkspaceError& e) { threw_nested = (e.kind == WorkspaceError::Kind::NestedWorkspace); }
    assert(threw_nested);
    std::filesystem::remove_all(tmp);
    std::cout << "  PASS: workspace discovery\n";
}

int main() {
    std::cout << "=== Workspace Full Test Suite ===" << std::endl;
    test_legacy_compat();
    test_pyproject_full_parse();
    test_dependency_groups();
    test_workspace_discovery();
    std::cout << "=== ALL TESTS PASSED ===" << std::endl;
    return 0;
}
