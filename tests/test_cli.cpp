#include "yv/cli.hpp"

#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

namespace {

int g_failures = 0;

void check(bool cond, const char* expr, int line) {
    if (!cond) {
        std::cerr << "FAIL line " << line << ": " << expr << "\n";
        ++g_failures;
    }
}

#define CHECK(expr) check((expr), #expr, __LINE__)

yv::cli::ParseResult run_parse(const std::vector<std::string>& args,
                               const std::vector<std::string>& env = {}) {
    std::vector<const char*> ptrs;
    ptrs.reserve(args.size());
    for (const auto& s : args) ptrs.push_back(s.c_str());
    return yv::cli::parse(static_cast<int>(ptrs.size()), ptrs.data(), env);
}

void test_globals_and_env() {
    auto r = run_parse({"yv", "-qq", "-vv", "--offline", "--no-config",
                        "--color", "always", "--cache-dir", "/tmp/c",
                        "--python-preference", "system",
                        "--preview-features", "pylock,publish",
                        "--allow-insecure-host", "localhost",
                        "cache", "dir"});
    CHECK(r.ok);
    CHECK(r.value.global.quiet == 2);
    CHECK(r.value.global.verbose == 2);
    CHECK(r.value.global.offline);
    CHECK(r.value.global.no_config);
    CHECK(r.value.global.color == yv::cli::ColorChoice::Always);
    CHECK(r.value.global.cache_dir == std::filesystem::path("/tmp/c"));
    CHECK(r.value.global.python_preference == yv::cli::PythonPreference::System);
    CHECK(r.value.global.preview_features.size() == 2);
    CHECK(r.value.global.allow_insecure_host.size() == 1);
    CHECK(yv::cli::get_if<yv::cli::CacheDirArgs>(r.value) != nullptr);

    // Переменные окружения UV_* и приоритет YV_*.
    auto e = run_parse({"yv", "cache", "dir"},
                       {"UV_OFFLINE=true", "YV_OFFLINE=0", "UV_CACHE_DIR=/uv/cache"});
    CHECK(e.ok);
    CHECK(!e.value.global.offline);
    CHECK(e.value.global.cache_dir == std::filesystem::path("/uv/cache"));
}

void test_project_commands() {
    // run + passthrough args после --.
    {
        auto r = run_parse({"yv", "run", "--with", "ruff", "--no-project",
                            "--python", "3.12", "--", "pytest", "-k", "fast"});
        CHECK(r.ok);
        const auto* a = yv::cli::get_if<yv::cli::RunArgs>(r.value);
        CHECK(a != nullptr);
        if (a) {
            CHECK(a->with.size() == 1 && a->with[0] == "ruff");
            CHECK(a->no_project);
            CHECK(a->python == "3.12");
            CHECK(a->command.size() == 1 && a->command[0] == "pytest");
            CHECK(a->passthrough_args.size() == 2 && a->passthrough_args[1] == "fast");
        }
    }
    // init.
    {
        auto r = run_parse({"yv", "init", "myproj", "--name", "demo", "--lib",
                            "--build-backend", "hatchling", "--vcs", "git"});
        CHECK(r.ok);
        const auto* a = yv::cli::get_if<yv::cli::InitArgs>(r.value);
        CHECK(a && a->path == std::filesystem::path("myproj") && a->lib);
        CHECK(a && a->build_backend == yv::cli::ProjectBuildBackend::Hatchling);
        CHECK(a && a->vcs == yv::cli::VersionControlSystem::Git);
    }
    // add.
    {
        auto r = run_parse({"yv", "add", "requests", "flask", "--dev", "--bounds", "lower"});
        CHECK(r.ok);
        const auto* a = yv::cli::get_if<yv::cli::AddArgs>(r.value);
        CHECK(a && a->packages.size() == 2 && a->dev.has_value());
        CHECK(a && a->bounds == yv::cli::AddBoundsKind::Lower);
    }
    // remove.
    {
        auto r = run_parse({"yv", "remove", "requests", "--optional", "cli"});
        CHECK(r.ok);
        const auto* a = yv::cli::get_if<yv::cli::RemoveArgs>(r.value);
        CHECK(a && a->packages.size() == 1 && a->optional == "cli");
    }
    // sync.
    {
        auto r = run_parse({"yv", "sync", "--locked", "--dry-run", "--all-extras", "--inexact"});
        CHECK(r.ok);
        const auto* a = yv::cli::get_if<yv::cli::SyncArgs>(r.value);
        CHECK(a && a->locked && a->dry_run && a->all_extras && a->inexact);
    }
    // lock.
    {
        auto r = run_parse({"yv", "lock", "--check", "--resolution", "lowest",
                            "--prerelease", "allow", "--fork-strategy", "requires-python"});
        CHECK(r.ok);
        const auto* a = yv::cli::get_if<yv::cli::LockArgs>(r.value);
        CHECK(a && a->check && a->resolution == yv::cli::ResolutionMode::Lowest);
        CHECK(a && a->prerelease == yv::cli::PrereleaseMode::Allow);
        CHECK(a && a->fork_strategy == yv::cli::ForkStrategy::RequiresPython);
    }
    // export.
    {
        auto r = run_parse({"yv", "export", "--format", "cyclonedx1.5", "--no-hashes", "-o", "out.json"});
        CHECK(r.ok);
        const auto* a = yv::cli::get_if<yv::cli::ExportArgs>(r.value);
        CHECK(a && a->format == yv::cli::ExportFormat::CycloneDx15 && a->no_hashes);
        CHECK(a && a->output_file == std::filesystem::path("out.json"));
    }
    // tree.
    {
        auto r = run_parse({"yv", "tree", "--depth", "3", "--invert", "--show-sizes"});
        CHECK(r.ok);
        const auto* a = yv::cli::get_if<yv::cli::TreeArgs>(r.value);
        CHECK(a && a->depth == 3 && a->invert && a->show_sizes);
    }
    // version.
    {
        auto r = run_parse({"yv", "version", "--bump", "minor", "--short", "--dry-run"});
        CHECK(r.ok);
        const auto* a = yv::cli::get_if<yv::cli::VersionArgs>(r.value);
        CHECK(a && a->bump == yv::cli::VersionBump::Minor && a->short_format && a->dry_run);
    }
    // format.
    {
        auto r = run_parse({"yv", "format", "--check", "--diff", "src"});
        CHECK(r.ok);
        const auto* a = yv::cli::get_if<yv::cli::FormatArgs>(r.value);
        CHECK(a && a->check && a->diff && a->paths.size() == 1);
    }
    // audit.
    {
        auto r = run_parse({"yv", "audit", "--ignore-unfixed", "--output-format", "sarif"});
        CHECK(r.ok);
        const auto* a = yv::cli::get_if<yv::cli::AuditArgs>(r.value);
        CHECK(a && a->ignore_unfixed && a->output_format == yv::cli::AuditOutputFormat::Sarif);
    }
    // build.
    {
        auto r = run_parse({"yv", "build", "--wheel", "--out-dir", "dist", "--no-build-isolation"});
        CHECK(r.ok);
        const auto* a = yv::cli::get_if<yv::cli::BuildArgs>(r.value);
        CHECK(a && a->wheel && a->no_build_isolation && a->out_dir == std::filesystem::path("dist"));
    }
    // publish.
    {
        auto r = run_parse({"yv", "publish", "a.whl", "--index", "pypi", "--dry-run"});
        CHECK(r.ok);
        const auto* a = yv::cli::get_if<yv::cli::PublishArgs>(r.value);
        CHECK(a && a->files.size() == 1 && a->index == "pypi" && a->dry_run);
    }
    // venv.
    {
        auto r = run_parse({"yv", "venv", ".venv", "--python", "3.12", "--seed", "--relocatable"});
        CHECK(r.ok);
        const auto* a = yv::cli::get_if<yv::cli::VenvArgs>(r.value);
        CHECK(a && a->path == std::filesystem::path(".venv") && a->seed && a->relocatable);
    }
}

void test_pip_tool_commands() {
    // pip install / compile / sync / uninstall / list / freeze / show / check / tree.
    {
        auto r = run_parse({"yv", "pip", "install", "requests", "-U", "--no-deps"});
        CHECK(r.ok);
        const auto* a = yv::cli::get_if<yv::cli::PipInstallArgs>(r.value);
        CHECK(a && a->packages.size() == 1 && a->upgrade && a->no_deps);
    }
    {
        auto r = run_parse({"yv", "pip", "compile", "requirements.in", "-o", "requirements.txt"});
        CHECK(r.ok);
        CHECK(yv::cli::get_if<yv::cli::PipCompileArgs>(r.value) != nullptr);
    }
    {
        auto r = run_parse({"yv", "pip", "sync", "requirements.txt", "--dry-run"});
        CHECK(r.ok);
        CHECK(yv::cli::get_if<yv::cli::PipSyncArgs>(r.value) != nullptr);
    }
    {
        auto r = run_parse({"yv", "pip", "uninstall", "requests"});
        CHECK(r.ok);
        CHECK(yv::cli::get_if<yv::cli::PipUninstallArgs>(r.value) != nullptr);
    }
    {
        auto r = run_parse({"yv", "pip", "list", "--outdated", "--format", "json"});
        CHECK(r.ok);
        const auto* a = yv::cli::get_if<yv::cli::PipListArgs>(r.value);
        CHECK(a && a->outdated && a->format == yv::cli::ListFormat::Json);
    }
    {
        auto r = run_parse({"yv", "pip", "freeze", "--exclude-editable"});
        CHECK(r.ok);
        CHECK(yv::cli::get_if<yv::cli::PipFreezeArgs>(r.value) != nullptr);
    }
    {
        auto r = run_parse({"yv", "pip", "show", "requests"});
        CHECK(r.ok);
        CHECK(yv::cli::get_if<yv::cli::PipShowArgs>(r.value) != nullptr);
    }
    {
        auto r = run_parse({"yv", "pip", "check"});
        CHECK(r.ok);
        CHECK(yv::cli::get_if<yv::cli::PipCheckArgs>(r.value) != nullptr);
    }
    {
        auto r = run_parse({"yv", "pip", "tree", "--depth", "2"});
        CHECK(r.ok);
        CHECK(yv::cli::get_if<yv::cli::PipTreeArgs>(r.value) != nullptr);
    }
    // tool run / install / list + yvx alias.
    {
        auto r = run_parse({"yv", "tool", "run", "--from", "ruff", "--", "ruff", "check"});
        CHECK(r.ok);
        const auto* a = yv::cli::get_if<yv::cli::ToolRunArgs>(r.value);
        CHECK(a && a->from == "ruff" && a->command.size() == 1 && a->command[0] == "ruff");
        CHECK(a && a->passthrough_args.size() == 1 && a->passthrough_args[0] == "check");
    }
    {
        auto r = run_parse({"yvx", "ruff", "check", "--fix"});
        CHECK(r.ok);
        CHECK(r.value.subcommand_path == "tool run");
        const auto* a = yv::cli::get_if<yv::cli::ToolRunArgs>(r.value);
        CHECK(a && a->command.size() == 1 && a->command[0] == "ruff");
        CHECK(a && a->passthrough_args.size() == 2);
    }
    {
        auto r = run_parse({"yv", "tool", "install", "ruff", "--force"});
        CHECK(r.ok);
        const auto* a = yv::cli::get_if<yv::cli::ToolInstallArgs>(r.value);
        CHECK(a && a->package == "ruff" && a->force);
    }
    {
        auto r = run_parse({"yv", "tool", "list", "--show-paths"});
        CHECK(r.ok);
        CHECK(yv::cli::get_if<yv::cli::ToolListArgs>(r.value) != nullptr);
    }
}

void test_python_and_misc_commands() {
    // python list / install / find / pin.
    {
        auto r = run_parse({"yv", "python", "list", "--all-versions", "--managed-python"});
        CHECK(r.ok);
        CHECK(yv::cli::get_if<yv::cli::PythonListArgs>(r.value) != nullptr);
    }
    {
        auto r = run_parse({"yv", "python", "install", "3.12", "--default"});
        CHECK(r.ok);
        const auto* a = yv::cli::get_if<yv::cli::PythonInstallArgs>(r.value);
        CHECK(a && a->version.size() == 1 && a->default_);
    }
    {
        auto r = run_parse({"yv", "python", "find", "3.11"});
        CHECK(r.ok);
        CHECK(yv::cli::get_if<yv::cli::PythonFindArgs>(r.value) != nullptr);
    }
    {
        auto r = run_parse({"yv", "python", "pin", "3.12"});
        CHECK(r.ok);
        CHECK(yv::cli::get_if<yv::cli::PythonPinArgs>(r.value) != nullptr);
    }
    // cache.
    for (const char* sub : {"clean", "prune", "dir", "size"}) {
        auto r = run_parse({"yv", "cache", sub});
        CHECK(r.ok);
    }
    // auth.
    for (const char* sub : {"login", "logout", "token"}) {
        auto r = run_parse({"yv", "auth", sub, "pypi"});
        CHECK(r.ok);
    }
    // workspace.
    for (const char* sub : {"list", "dir", "metadata"}) {
        auto r = run_parse({"yv", "workspace", sub});
        CHECK(r.ok);
    }
    // self version.
    {
        auto r = run_parse({"yv", "self", "version"});
        CHECK(r.ok);
        CHECK(yv::cli::get_if<yv::cli::SelfVersionArgs>(r.value) != nullptr);
    }
    // generate-shell-completion.
    {
        for (const char* shell : {"bash", "zsh", "fish", "elvish", "powershell", "nushell"}) {
            auto r = run_parse({"yv", "generate-shell-completion", shell});
            CHECK(r.ok);
            const auto* a = yv::cli::get_if<yv::cli::GenerateShellCompletionArgs>(r.value);
            CHECK(a != nullptr);
            if (a) {
                auto script = yv::cli::generate_shell_completion(a->shell);
                CHECK(script.find("yv") != std::string::npos);
                CHECK(script.find("generate-shell-completion") != std::string::npos);
            }
        }
    }
    // help & version.
    {
        CHECK(run_parse({"yv", "--version"}).ok);
        CHECK(yv::cli::get_if<yv::cli::VersionArgs>(run_parse({"yv", "--version"}).value) != nullptr);
        CHECK(run_parse({"yv", "run", "--help"}).ok);
        CHECK(yv::cli::get_if<yv::cli::HelpArgs>(run_parse({"yv", "run", "--help"}).value) != nullptr);
    }
}

}  // namespace

int main() {
    test_globals_and_env();
    test_project_commands();
    test_pip_tool_commands();
    test_python_and_misc_commands();
    if (g_failures > 0) {
        std::cerr << g_failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "All CLI tests passed\n";
    return 0;
}
