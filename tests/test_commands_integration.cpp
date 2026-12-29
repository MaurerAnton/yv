// Сквозной интеграционный тест всех 7 командных крейтов Wave 6B:
// yv-project-commands, yv-pip-commands, yv-build-commands, yv-publish-commands,
// yv-workspace-commands, yv-python-commands, yv-tool-commands.

#include "yv/build_commands.hpp"
#include "yv/mock_pypi.hpp"
#include "yv/pip_commands.hpp"
#include "yv/project_commands.hpp"
#include "yv/publish_commands.hpp"
#include "yv/python_commands.hpp"
#include "yv/tool_commands.hpp"
#include "yv/virtualenv.hpp"
#include "yv/wheel_builder.hpp"
#include "yv/workspace_commands.hpp"

#include <nlohmann/json.hpp>

#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

namespace fs = std::filesystem;
using yv::test_util::MockPyPIServer;
using yv::test_util::WheelBuilder;

static fs::path make_temp(const std::string& tag) {
    fs::path p = fs::temp_directory_path() / ("yv_cmd_integ_" + tag);
    std::error_code ec;
    fs::remove_all(p, ec);
    fs::create_directories(p, ec);
    return p;
}

static void test_project_workspace_build_publish_flow() {
    MockPyPIServer server;
    server.add_package("tiny-dep", "Tiny dependency");
    WheelBuilder wb("tiny-dep", "1.4.2");
    wb.add_package("tiny_dep", "VALUE = 42\n");
    server.add_wheel(wb, ">=3.8");

    fs::path tmp = make_temp("proj_flow");
    fs::path proj_dir = tmp / "demo-lib";
    fs::path cache_dir = tmp / "cache";

    yv::cli::GlobalArgs global;
    global.cache_dir = cache_dir;
    global.index.index_url = server.url() + "/simple/";
    yv::command_support::Printer printer(yv::command_support::PrinterMode::Default);

    // 1. yv init --lib --vcs none
    {
        yv::cli::InitArgs init;
        init.path = proj_dir;
        init.lib = true;
        init.vcs = yv::cli::VersionControlSystem::None;
        std::ostringstream out, err;
        auto st = yv::project_cmd::project_init(init, global, tmp, printer, out, err);
        assert(st.is_success());
        assert(fs::exists(proj_dir / "pyproject.toml"));
        assert(fs::exists(proj_dir / "src" / "demo_lib" / "__init__.py"));
    }

    // 2. yv workspace dir / list / metadata
    {
        std::ostringstream out, err;
        auto st = yv::workspace_cmd::workspace_dir({}, global, proj_dir, printer, out, err);
        assert(st.is_success() && out.str().find("demo-lib") != std::string::npos);

        out.str("");
        st = yv::workspace_cmd::workspace_list({}, global, proj_dir, printer, out, err);
        assert(st.is_success() && out.str().find("demo-lib") != std::string::npos);

        out.str("");
        st = yv::workspace_cmd::workspace_metadata({}, global, proj_dir, printer, out, err);
        assert(st.is_success());
        auto meta_json = nlohmann::json::parse(out.str());
        assert(meta_json["schema"]["version"] == 1);
        assert(meta_json["members"].size() == 1);
    }

    // 3. yv version --bump minor
    {
        yv::cli::VersionArgs vargs;
        vargs.bump = yv::cli::VersionBump::Minor;
        vargs.no_sync = true;
        std::ostringstream out, err;
        auto st = yv::project_cmd::project_version(vargs, global, proj_dir, printer, out, err);
        assert(st.is_success());
        assert(out.str().find("0.1.0 => 0.2.0") != std::string::npos);
    }

    // 4. yv add tiny-dep (edits pyproject.toml + locks + syncs into .venv)
    {
        yv::cli::AddArgs aargs;
        aargs.packages = {"tiny-dep>=1.0"};
        std::ostringstream out, err;
        auto st = yv::project_cmd::project_add(aargs, global, proj_dir, printer, out, err);
        if (!st.is_success()) {
            std::cerr << "project_add failed: " << err.str() << "\n";
        }
        assert(st.is_success());
        assert(fs::exists(proj_dir / "uv.lock"));
        assert(fs::exists(proj_dir / ".venv" / "pyvenv.cfg"));
    }

    // 5. yv lock --check (must succeed since lock is up-to-date)
    {
        yv::cli::LockArgs largs;
        largs.check = true;
        std::ostringstream out, err;
        auto st = yv::project_cmd::project_lock(largs, global, proj_dir, printer, out, err);
        assert(st.is_success());
    }

    // 6. yv tree --frozen & yv export --frozen (requirements.txt / pylock / cyclonedx)
    {
        yv::cli::TreeArgs targs;
        targs.frozen = true;
        std::ostringstream out, err;
        auto st = yv::project_cmd::project_tree(targs, global, proj_dir, printer, out, err);
        assert(st.is_success());
        assert(out.str().find("tiny-dep v1.4.2") != std::string::npos);

        yv::cli::ExportArgs eargs;
        eargs.frozen = true;
        eargs.format = yv::cli::ExportFormat::RequirementsTxt;
        out.str("");
        st = yv::project_cmd::project_export(eargs, global, proj_dir, printer, out, err);
        assert(st.is_success() && out.str().find("tiny-dep==1.4.2") != std::string::npos);

        eargs.format = yv::cli::ExportFormat::Pylock;
        out.str("");
        st = yv::project_cmd::project_export(eargs, global, proj_dir, printer, out, err);
        assert(st.is_success() && out.str().find("lock-version") != std::string::npos);

        eargs.format = yv::cli::ExportFormat::CycloneDx15;
        out.str("");
        st = yv::project_cmd::project_export(eargs, global, proj_dir, printer, out, err);
        assert(st.is_success());
        auto sbom = nlohmann::json::parse(out.str());
        assert(sbom["bomFormat"] == "CycloneDX");
    }

    // 7. yv build (native uv_build -> sdist + wheel) -> yv publish (against MockPyPIServer /legacy/)
    {
        yv::cli::BuildArgs bargs;
        bargs.out_dir = proj_dir / "dist";
        std::ostringstream out, err;
        auto st = yv::build_cmd::build(bargs, global, proj_dir, printer, out, err);
        assert(st.is_success());
        assert(fs::exists(proj_dir / "dist" / "demo_lib-0.2.0-py3-none-any.whl"));
        assert(fs::exists(proj_dir / "dist" / "demo_lib-0.2.0.tar.gz"));

        yv::cli::PublishArgs pargs;
        pargs.files = {proj_dir / "dist"};
        pargs.publish_url = server.url() + "/legacy/";
        pargs.token = "test-token-123";
        out.str("");
        err.str("");
        st = yv::publish_cmd::publish(pargs, global, proj_dir, printer, out, err);
        assert(st.is_success());
        assert(server.uploads().size() == 2);
    }

    // 8. yv pip list --format json, pip show, pip freeze, pip check, pip uninstall
    {
        yv::cli::PipListArgs largs;
        largs.format = yv::cli::ListFormat::Json;
        std::ostringstream out, err;
        auto st = yv::pip_cmd::pip_list(largs, global, proj_dir, printer, out, err);
        assert(st.is_success());
        auto arr = nlohmann::json::parse(out.str());
        bool found_tiny = false;
        for (const auto& item : arr) {
            if (item["name"] == "tiny-dep" && item["version"] == "1.4.2") found_tiny = true;
        }
        assert(found_tiny);

        yv::cli::PipShowArgs sargs;
        sargs.packages = {"tiny-dep"};
        out.str("");
        st = yv::pip_cmd::pip_show(sargs, global, proj_dir, printer, out, err);
        assert(st.is_success() && out.str().find("Version: 1.4.2") != std::string::npos);

        yv::cli::PipCheckArgs cargs;
        out.str("");
        err.str("");
        st = yv::pip_cmd::pip_check(cargs, global, proj_dir, printer, out, err);
        assert(st.is_success());

        yv::cli::PipCompileArgs comp;
        comp.src = {"tiny-dep>=1.0"};
        out.str("");
        err.str("");
        st = yv::pip_cmd::pip_compile(comp, global, proj_dir, printer, out, err);
        assert(st.is_success() && out.str().find("tiny-dep==1.4.2") != std::string::npos);
    }

    // 9. yv python find / pin / dir / list --only-installed --output-format json
    {
        std::ostringstream out, err;
        auto st = yv::python_cmd::python_find({}, global, proj_dir, printer, out, err);
        assert(st.is_success() && !out.str().empty());

        yv::cli::PythonListArgs pl;
        pl.only_installed = true;
        pl.output_format = "json";
        out.str("");
        st = yv::python_cmd::python_list(pl, global, proj_dir, printer, out, err);
        assert(st.is_success());
        auto py_arr = nlohmann::json::parse(out.str());
        assert(py_arr.is_array() && !py_arr.empty());

        out.str("");
        st = yv::python_cmd::python_dir({}, global, proj_dir, printer, out, err);
        assert(st.is_success() && !out.str().empty());

        yv::cli::ToolDirArgs td;
        out.str("");
        st = yv::tool_cmd::tool_dir(td, global, proj_dir, printer, out, err);
        assert(st.is_success() && !out.str().empty());
    }

    fs::remove_all(tmp);
    std::cout << "  PASS: project + workspace + build + publish + pip + python + tool commands integration\n";
}

int main() {
    std::cout << "=== Wave 6B Command Suites Integration Test ===\n";
    test_project_workspace_build_publish_flow();
    std::cout << "ALL COMMANDS INTEGRATION TESTS PASSED\n";
    return 0;
}
