// yv-project-commands: реализация `yv init`, `yv add`, `yv remove`, `yv version`.

#include "yv/project_commands.hpp"
#include "project_common.hpp"

#include "yv/fs.hpp"
#include "yv/normalize.hpp"
#include "yv/pep440.hpp"
#include "yv/pep508.hpp"
#include "yv/project_edit.hpp"
#include "yv/requirements.hpp"
#include "yv/scripts.hpp"
#include "yv/unix.hpp"
#include "yv/version.hpp"
#include "yv/workspace.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <ostream>
#include <sstream>
#include <string>
#include <vector>

namespace yv::project_cmd {

namespace fs = std::filesystem;

namespace {

/// Преобразовать имя проекта в допустимое имя Python-модуля (`my-app` -> `my_app`).
std::string to_module_name(std::string_view pkg_name) {
    std::string out;
    out.reserve(pkg_name.size());
    for (char c : pkg_name) {
        if (std::isalnum(static_cast<unsigned char>(c))) {
            out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        } else {
            out.push_back('_');
        }
    }
    if (out.empty() || std::isdigit(static_cast<unsigned char>(out[0]))) {
        out.insert(out.begin(), '_');
    }
    return out;
}

/// Прочитать содержимое файла целиком.
std::string read_text(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in.is_open()) {
        throw std::runtime_error("Failed to open `" + p.string() + "`");
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

/// Сформировать блок `[build-system]` для выбранного бэкенда сборки.
std::string render_build_system(yv::cli::ProjectBuildBackend backend) {
    switch (backend) {
        case yv::cli::ProjectBuildBackend::Hatchling:
            return "[build-system]\nrequires = [\"hatchling\"]\nbuild-backend = \"hatchling.build\"\n";
        case yv::cli::ProjectBuildBackend::Flit:
            return "[build-system]\nrequires = [\"flit_core>=3.2,<4\"]\nbuild-backend = \"flit_core.buildapi\"\n";
        case yv::cli::ProjectBuildBackend::Setuptools:
            return "[build-system]\nrequires = [\"setuptools>=61\"]\nbuild-backend = \"setuptools.build_meta\"\n";
        case yv::cli::ProjectBuildBackend::Pdm:
            return "[build-system]\nrequires = [\"pdm-backend\"]\nbuild-backend = \"pdm.backend\"\n";
        case yv::cli::ProjectBuildBackend::Poetry:
            return "[build-system]\nrequires = [\"poetry-core>=2.0.0,<3.0.0\"]\nbuild-backend = \"poetry.core.masonry.api\"\n";
        case yv::cli::ProjectBuildBackend::Maturin:
            return "[build-system]\nrequires = [\"maturin>=1.0,<2.0\"]\nbuild-backend = \"maturin\"\n";
        case yv::cli::ProjectBuildBackend::None:
            return "";
        case yv::cli::ProjectBuildBackend::Uv:
        case yv::cli::ProjectBuildBackend::UvBuild:
        default:
            return "[build-system]\nrequires = [\"uv_build>=0.6.0,<1.0.0\"]\nbuild-backend = \"uv_build\"\n";
    }
}

/// Повысить версию PEP 440 согласно `--bump`.
std::string compute_bumped_version(const std::string& current, yv::cli::VersionBump bump) {
    auto ver = yv::Version::parse(current);
    std::vector<std::uint64_t> rel = ver.release();
    while (rel.size() < 3) rel.push_back(0);

    switch (bump) {
        case yv::cli::VersionBump::Major:
            rel[0] += 1;
            rel[1] = 0;
            rel[2] = 0;
            return std::to_string(rel[0]) + "." + std::to_string(rel[1]) + "." + std::to_string(rel[2]);
        case yv::cli::VersionBump::Minor:
            rel[1] += 1;
            rel[2] = 0;
            return std::to_string(rel[0]) + "." + std::to_string(rel[1]) + "." + std::to_string(rel[2]);
        case yv::cli::VersionBump::Patch:
            rel[2] += 1;
            return std::to_string(rel[0]) + "." + std::to_string(rel[1]) + "." + std::to_string(rel[2]);
        case yv::cli::VersionBump::Stable:
            return std::to_string(rel[0]) + "." + std::to_string(rel[1]) + "." + std::to_string(rel[2]);
        case yv::cli::VersionBump::Alpha: {
            std::uint64_t n = 1;
            if (ver.pre().has_value() && ver.pre()->kind == yv::PrereleaseKind::Alpha) {
                n = ver.pre()->number + 1;
            }
            return std::to_string(rel[0]) + "." + std::to_string(rel[1]) + "." + std::to_string(rel[2]) +
                   "a" + std::to_string(n);
        }
        case yv::cli::VersionBump::Beta: {
            std::uint64_t n = 1;
            if (ver.pre().has_value() && ver.pre()->kind == yv::PrereleaseKind::Beta) {
                n = ver.pre()->number + 1;
            }
            return std::to_string(rel[0]) + "." + std::to_string(rel[1]) + "." + std::to_string(rel[2]) +
                   "b" + std::to_string(n);
        }
        case yv::cli::VersionBump::Rc: {
            std::uint64_t n = 1;
            if (ver.pre().has_value() && ver.pre()->kind == yv::PrereleaseKind::Rc) {
                n = ver.pre()->number + 1;
            }
            return std::to_string(rel[0]) + "." + std::to_string(rel[1]) + "." + std::to_string(rel[2]) +
                   "rc" + std::to_string(n);
        }
        case yv::cli::VersionBump::Post: {
            std::uint64_t n = ver.post().has_value() ? (*ver.post() + 1) : 1;
            return std::to_string(rel[0]) + "." + std::to_string(rel[1]) + "." + std::to_string(rel[2]) +
                   ".post" + std::to_string(n);
        }
        case yv::cli::VersionBump::Dev: {
            std::uint64_t n = ver.dev().has_value() ? (*ver.dev() + 1) : 1;
            return std::to_string(rel[0]) + "." + std::to_string(rel[1]) + "." + std::to_string(rel[2]) +
                   ".dev" + std::to_string(n);
        }
    }
    return current;
}

} // namespace

yv::command_support::ExitStatus project_init(
    const yv::cli::InitArgs& args,
    const yv::cli::GlobalArgs& global,
    const fs::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& /*out*/,
    std::ostream& err) {
    try {
        const fs::path base_dir = detail::effective_project_dir(global, cwd);

        // Определяем требуемую версию Python (например ">=3.12").
        std::string req_py = ">=3.12";
        std::string pin_py = "3.12";
        if (args.python.has_value() && !args.python->empty()) {
            if (args.python->find_first_of("><=!") != std::string::npos) {
                req_py = *args.python;
            } else {
                req_py = ">=" + *args.python;
                pin_py = *args.python;
            }
        } else if (auto def = yv::python::Interpreter::find_default_python(); def.has_value()) {
            pin_py = std::to_string(def->python_major) + "." + std::to_string(def->python_minor);
            req_py = ">=" + pin_py;
        }

        // 1. Режим PEP 723 скрипта (`yv init --script foo.py`).
        if (args.script) {
            fs::path script_path = args.path.has_value()
                                       ? (args.path->is_absolute() ? *args.path : (base_dir / *args.path))
                                       : (base_dir / "main.py");
            if (script_path.parent_path().empty() == false) {
                fs::create_directories(script_path.parent_path());
            }
            auto cres = yv::scripts::Pep723Script::create(script_path, req_py, std::nullopt, args.bare);
            if (!cres.ok()) {
                err << "error: " << cres.error().to_string() << "\n";
                return yv::command_support::ExitStatus::Failure;
            }
            if (printer.stderr_enabled()) {
                err << "Initialized script at `" << script_path.string() << "`\n";
            }
            return yv::command_support::ExitStatus::Success;
        }

        // 2. Проектный каталог (`--app` / `--lib` / `--package` / `--bare`).
        fs::path proj_dir = args.path.has_value()
                                ? (args.path->is_absolute() ? *args.path : (base_dir / *args.path))
                                : base_dir;
        proj_dir = proj_dir.lexically_normal();
        fs::create_directories(proj_dir);

        const fs::path pyproject_path = proj_dir / "pyproject.toml";
        if (fs::exists(pyproject_path)) {
            err << "error: Project is already initialized in `" << proj_dir.string()
                << "` (`pyproject.toml` file exists)\n";
            return yv::command_support::ExitStatus::Failure;
        }

        std::string raw_name = args.name.value_or(proj_dir.filename().string());
        if (raw_name.empty() || raw_name == ".") raw_name = "project";
        const std::string pkg_name = yv::PackageName::normalize(raw_name);
        const std::string mod_name = to_module_name(pkg_name);

        const bool is_lib = args.lib;
        const bool is_package = is_lib || args.package ||
                                (args.build_backend.has_value() && !args.no_package);

        std::ostringstream toml;
        toml << "[project]\n";
        toml << "name = \"" << pkg_name << "\"\n";
        toml << "version = \"0.1.0\"\n";
        toml << "description = \"" << args.description.value_or("Add your description here") << "\"\n";
        if (!args.no_readme && !args.bare) {
            toml << "readme = \"README.md\"\n";
        }
        toml << "requires-python = \"" << req_py << "\"\n";
        toml << "dependencies = []\n";

        if (is_package && !is_lib) {
            toml << "\n[project.scripts]\n";
            toml << pkg_name << " = \"" << mod_name << ":main\"\n";
        }

        if (is_package) {
            auto backend = args.build_backend.value_or(yv::cli::ProjectBuildBackend::UvBuild);
            std::string bs = render_build_system(backend);
            if (!bs.empty()) {
                toml << "\n" << bs;
            }
        }

        yv::fs_util::write_atomic(pyproject_path, toml.str());

        if (!args.bare) {
            if (!args.no_readme && !fs::exists(proj_dir / "README.md")) {
                yv::fs_util::write_atomic(proj_dir / "README.md", "");
            }
            if (!args.no_pin_python && !fs::exists(proj_dir / ".python-version")) {
                yv::fs_util::write_atomic(proj_dir / ".python-version", pin_py + "\n");
            }
            if (is_package) {
                fs::path pkg_dir = proj_dir / "src" / mod_name;
                fs::create_directories(pkg_dir);
                if (is_lib) {
                    yv::fs_util::write_atomic(
                        pkg_dir / "__init__.py",
                        "def hello() -> str:\n    return \"Hello from " + pkg_name + "!\"\n");
                    yv::fs_util::write_atomic(pkg_dir / "py.typed", "");
                } else {
                    yv::fs_util::write_atomic(
                        pkg_dir / "__init__.py",
                        "def main() -> None:\n    print(\"Hello from " + pkg_name + "!\")\n");
                }
            } else if (!fs::exists(proj_dir / "main.py")) {
                yv::fs_util::write_atomic(
                    proj_dir / "main.py",
                    "def main():\n    print(\"Hello from " + pkg_name + "!\")\n\n\n"
                    "if __name__ == \"__main__\":\n    main()\n");
            }
        }

        // Инициализация Git-репозитория (если не `--vcs none` и не внутри существующего `.git`).
        const bool want_git = !args.bare &&
                              (!args.vcs.has_value() || *args.vcs == yv::cli::VersionControlSystem::Git);
        if (want_git && !fs::exists(proj_dir / ".git")) {
            yv::unix_util::SubprocessOptions gopts;
            gopts.cwd = proj_dir;
            (void)yv::unix_util::run_subprocess({"git", "init", "-q"}, gopts);
            if (!fs::exists(proj_dir / ".gitignore")) {
                yv::fs_util::write_atomic(
                    proj_dir / ".gitignore",
                    "__pycache__/\n*.py[oc]\nbuild/\ndist/\nwheels/\n*.egg-info\n.venv\n");
            }
        }

        // Если проект создан внутри существующего воркспейса (и не --no-workspace), добавляем его в members.
        if (!args.no_workspace && proj_dir.has_parent_path()) {
            if (auto parent_ws = yv::workspace::Workspace::find_enclosing_workspace(proj_dir.parent_path());
                parent_ws.has_value() && *parent_ws != proj_dir) {
                fs::path root_pp = *parent_ws / "pyproject.toml";
                std::error_code ec;
                fs::path rel = fs::relative(proj_dir, *parent_ws, ec);
                if (!ec && !rel.empty() && fs::is_regular_file(root_pp, ec)) {
                    try {
                        auto mut = yv::project_edit::PyProjectTomlMut::from_toml(read_text(root_pp));
                        mut.add_workspace_member(rel.generic_string());
                        mut.write_atomic(root_pp);
                    } catch (...) {
                    }
                }
            }
        }

        if (printer.stderr_enabled()) {
            err << "Initialized project `" << pkg_name << "` at `" << proj_dir.string() << "`\n";
        }
        return yv::command_support::ExitStatus::Success;
    } catch (const std::exception& e) {
        err << "error: " << e.what() << "\n";
        return yv::command_support::ExitStatus::Failure;
    }
}

yv::command_support::ExitStatus project_add(
    const yv::cli::AddArgs& args,
    const yv::cli::GlobalArgs& global,
    const fs::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err) {
    try {
        const fs::path work_dir = detail::effective_project_dir(global, cwd);

        std::vector<std::string> reqs = args.packages;
        for (const auto& rf : args.requirements) {
            fs::path p = rf.is_absolute() ? rf : (work_dir / rf);
            auto spec = yv::requirements::RequirementsSpecification::from_file(p);
            for (const auto& entry : spec.requirements) {
                if (!entry.raw.empty()) reqs.push_back(entry.raw);
            }
        }
        if (reqs.empty()) {
            err << "error: Provide at least one package or `-r <file>` to add\n";
            return yv::command_support::ExitStatus::Failure;
        }

        // 1. Добавление в PEP 723 скрипт (`yv add --script foo.py ...`).
        if (!args.script.empty()) {
            fs::path spath = args.script[0].is_absolute() ? args.script[0] : (work_dir / args.script[0]);
            auto parsed = yv::scripts::Pep723Script::from_path(spath);
            if (!parsed.ok()) {
                err << "error: " << parsed.error().to_string() << "\n";
                return yv::command_support::ExitStatus::Failure;
            }
            if (!parsed.value().has_value()) {
                auto cres = yv::scripts::Pep723Script::create(spath, ">=3.12", read_text(spath));
                if (!cres.ok()) {
                    err << "error: " << cres.error().to_string() << "\n";
                    return yv::command_support::ExitStatus::Failure;
                }
                parsed = yv::scripts::Pep723Script::from_path(spath);
            }
            auto script = std::move(*parsed.value());
            for (const auto& r : reqs) {
                auto ares = script.add_dependency(r);
                if (!ares.ok()) {
                    err << "error: " << ares.error().to_string() << "\n";
                    return yv::command_support::ExitStatus::Failure;
                }
            }
            if (printer.stderr_enabled()) {
                err << "Updated `" << spath.string() << "`\n";
            }
            return yv::command_support::ExitStatus::Success;
        }

        // 2. Добавление в `pyproject.toml` проекта/воркспейса.
        auto ws = yv::workspace::Workspace::discover(work_dir);
        fs::path target_dir = ws.root();
        if (args.package.has_value() && !args.package->empty()) {
            const auto* member = ws.find_package(*args.package);
            if (!member) {
                err << "error: Package `" << *args.package << "` not found in workspace\n";
                return yv::command_support::ExitStatus::Failure;
            }
            target_dir = member->root_dir;
        } else if (auto cur = yv::workspace::Project::try_discover(work_dir); cur.has_value()) {
            target_dir = cur->root();
        }

        const fs::path pyproject_path = target_dir / "pyproject.toml";
        auto mut = yv::project_edit::PyProjectTomlMut::from_toml(read_text(pyproject_path));

        for (const auto& raw_req : reqs) {
            std::string req_to_add = raw_req;
            std::string pkg_name;

            // Если передан локальный путь каталога или editable-путь — записываем source в [tool.uv.sources].
            fs::path cand_path(raw_req);
            fs::path full_cand = cand_path.is_absolute() ? cand_path : (target_dir / cand_path);
            std::error_code ec;
            if (fs::is_directory(full_cand, ec) && fs::exists(full_cand / "pyproject.toml", ec)) {
                auto sub_py = yv::workspace::PyProjectToml::from_path(full_cand / "pyproject.toml");
                if (sub_py.project.has_value()) {
                    pkg_name = sub_py.project->name.normalized();
                    req_to_add = pkg_name;
                    std::string src_val = "{ path = \"" + raw_req + "\"";
                    if (args.editable) src_val += ", editable = true";
                    src_val += " }";
                    mut.add_source(pkg_name, src_val);
                }
            } else {
                auto parsed = yv::Requirement::parse(raw_req);
                pkg_name = yv::PackageName::normalize(parsed.name);
                if (!args.index.empty()) {
                    mut.add_source(pkg_name, "{ index = \"" + args.index[0] + "\" }");
                }
            }

            if (args.dev.has_value()) {
                mut.add_dependency_group_requirement(*args.dev, req_to_add, pkg_name);
            } else if (args.group.has_value()) {
                mut.add_dependency_group_requirement(*args.group, req_to_add, pkg_name);
            } else if (args.optional.has_value()) {
                mut.add_optional_dependency(*args.optional, req_to_add, pkg_name);
            } else {
                mut.add_dependency(req_to_add, pkg_name);
            }
        }

        mut.write_atomic(pyproject_path);

        if (args.frozen || args.no_sync) {
            return yv::command_support::ExitStatus::Success;
        }

        // Автоматическая блокировка и синхронизация окружения после `yv add`.
        yv::cli::SyncArgs sargs;
        sargs.locked = args.locked;
        sargs.frozen = args.frozen;
        sargs.upgrade = args.upgrade;
        sargs.python = args.python;
        sargs.active = args.active;
        return project_sync(sargs, global, cwd, printer, out, err);
    } catch (const std::exception& e) {
        err << "error: " << e.what() << "\n";
        return yv::command_support::ExitStatus::Failure;
    }
}

yv::command_support::ExitStatus project_remove(
    const yv::cli::RemoveArgs& args,
    const yv::cli::GlobalArgs& global,
    const fs::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err) {
    try {
        if (args.packages.empty()) {
            err << "error: Provide at least one package to remove\n";
            return yv::command_support::ExitStatus::Failure;
        }

        const fs::path work_dir = detail::effective_project_dir(global, cwd);

        if (!args.script.empty()) {
            fs::path spath = args.script[0].is_absolute() ? args.script[0] : (work_dir / args.script[0]);
            auto parsed = yv::scripts::Pep723Script::from_path(spath);
            if (!parsed.ok() || !parsed.value().has_value()) {
                err << "error: Script `" << spath.string() << "` does not contain PEP 723 metadata\n";
                return yv::command_support::ExitStatus::Failure;
            }
            auto script = std::move(*parsed.value());
            for (const auto& pkg : args.packages) {
                auto rres = script.remove_dependency(pkg);
                if (!rres.ok() || !rres.value()) {
                    err << "warning: Dependency `" << pkg << "` was not found in `" << spath.string() << "`\n";
                }
            }
            return yv::command_support::ExitStatus::Success;
        }

        auto ws = yv::workspace::Workspace::discover(work_dir);
        fs::path target_dir = ws.root();
        if (args.package.has_value() && !args.package->empty()) {
            const auto* member = ws.find_package(*args.package);
            if (!member) {
                err << "error: Package `" << *args.package << "` not found in workspace\n";
                return yv::command_support::ExitStatus::Failure;
            }
            target_dir = member->root_dir;
        } else if (auto cur = yv::workspace::Project::try_discover(work_dir); cur.has_value()) {
            target_dir = cur->root();
        }

        const fs::path pyproject_path = target_dir / "pyproject.toml";
        auto mut = yv::project_edit::PyProjectTomlMut::from_toml(read_text(pyproject_path));

        for (const auto& pkg : args.packages) {
            bool removed = false;
            if (args.dev.has_value()) {
                removed = mut.remove_dependency_group_requirement(*args.dev, pkg);
            } else if (args.group.has_value()) {
                removed = mut.remove_dependency_group_requirement(*args.group, pkg);
            } else if (args.optional.has_value()) {
                removed = mut.remove_optional_dependency(*args.optional, pkg);
            } else {
                removed = mut.remove_dependency(pkg);
            }
            if (!removed) {
                err << "error: The dependency `" << pkg << "` could not be found in `pyproject.toml`\n";
                return yv::command_support::ExitStatus::Failure;
            }
            (void)mut.remove_source(pkg);
        }

        mut.write_atomic(pyproject_path);

        if (args.frozen || args.no_sync) {
            return yv::command_support::ExitStatus::Success;
        }

        yv::cli::SyncArgs sargs;
        sargs.locked = args.locked;
        sargs.frozen = args.frozen;
        sargs.active = args.active;
        return project_sync(sargs, global, cwd, printer, out, err);
    } catch (const std::exception& e) {
        err << "error: " << e.what() << "\n";
        return yv::command_support::ExitStatus::Failure;
    }
}

yv::command_support::ExitStatus project_version(
    const yv::cli::VersionArgs& args,
    const yv::cli::GlobalArgs& global,
    const fs::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err) {
    try {
        const fs::path work_dir = detail::effective_project_dir(global, cwd);
        const bool is_mutating = args.value.has_value() || args.bump.has_value();

        // Если мы внутри проекта с `[project].version` — показываем или обновляем версию проекта!
        auto proj = yv::workspace::Project::try_discover(work_dir);
        if (!proj.has_value() || !proj->pyproject_toml().project.has_value() ||
            !proj->pyproject_toml().project->version.has_value()) {
            if (is_mutating) {
                err << "error: No `[project]` with a static `version` field found in `"
                    << work_dir.string() << "`\n";
                return yv::command_support::ExitStatus::Failure;
            }
            // Без проекта — печатаем версию самого бинарника yv (паритет с `uv version` / `uv --version`).
            if (args.output_format == yv::cli::VersionOutputFormat::Json) {
                nlohmann::json j;
                j["package_name"] = nullptr;
                j["version"] = std::string(yv::version());
                j["commit_info"] = nullptr;
                out << j.dump(2) << "\n";
            } else if (args.short_format) {
                out << yv::version() << "\n";
            } else {
                out << "yv " << yv::version() << "\n";
            }
            return yv::command_support::ExitStatus::Success;
        }

        const std::string pkg_name = proj->name();
        const std::string old_version = *proj->pyproject_toml().project->version;

        if (!is_mutating) {
            if (args.output_format == yv::cli::VersionOutputFormat::Json) {
                nlohmann::json j;
                j["package_name"] = pkg_name;
                j["version"] = old_version;
                out << j.dump(2) << "\n";
            } else if (args.short_format) {
                out << old_version << "\n";
            } else {
                out << pkg_name << " " << old_version << "\n";
            }
            return yv::command_support::ExitStatus::Success;
        }

        std::string new_version = args.value.has_value()
                                      ? *args.value
                                      : compute_bumped_version(old_version, *args.bump);
        // Валидируем новую версию по PEP 440.
        (void)yv::Version::parse(new_version);

        if (!args.dry_run) {
            const fs::path pp = proj->root() / "pyproject.toml";
            auto mut = yv::project_edit::PyProjectTomlMut::from_toml(read_text(pp));
            mut.set_version(new_version);
            mut.write_atomic(pp);
        }

        if (args.output_format == yv::cli::VersionOutputFormat::Json) {
            nlohmann::json j;
            j["package_name"] = pkg_name;
            j["version"] = new_version;
            j["previous_version"] = old_version;
            out << j.dump(2) << "\n";
        } else if (args.short_format) {
            out << new_version << "\n";
        } else {
            out << pkg_name << " " << old_version << " => " << new_version << "\n";
        }

        if (!args.dry_run && !args.frozen && !args.no_sync) {
            fs::path lock_path = proj->workspace().root() / "uv.lock";
            if (fs::exists(lock_path)) {
                yv::cli::LockArgs largs;
                largs.locked = args.locked;
                (void)project_lock(largs, global, cwd, printer, out, err);
            }
        }
        return yv::command_support::ExitStatus::Success;
    } catch (const std::exception& e) {
        err << "error: " << e.what() << "\n";
        return yv::command_support::ExitStatus::Failure;
    }
}

} // namespace yv::project_cmd
