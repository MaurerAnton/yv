// yv-project-commands: реализация `yv tree`, `yv export`, `yv audit`, `yv format`.

#include "yv/project_commands.hpp"
#include "project_common.hpp"

#include "yv/audit_operations.hpp"
#include "yv/bin_install.hpp"
#include "yv/cache.hpp"
#include "yv/client/registry_client.hpp"
#include "yv/dispatch.hpp"
#include "yv/fs.hpp"
#include "yv/lock.hpp"
#include "yv/lock_operations.hpp"
#include "yv/unix.hpp"
#include "yv/workspace.hpp"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <ostream>
#include <string>
#include <vector>

namespace yv::project_cmd {

namespace fs = std::filesystem;

namespace {

/// Загрузить (или обновить согласно `--locked`/`--frozen`) `uv.lock` для команд tree/export/audit.
yv::lock_ops::LockOutcome load_or_lock_for_inspection(
    const fs::path& work_dir,
    const std::optional<fs::path>& script_opt,
    bool locked,
    bool frozen,
    const std::optional<std::string>& python_opt,
    const yv::cli::GlobalArgs& global,
    const yv::command_support::Printer& printer,
    std::ostream& err) {
    auto target = yv::lock_ops::discover_lock_target(work_dir, script_opt);
    auto interp = detail::select_base_interpreter(python_opt, target.root_dir);
    auto cache = yv::cache::Cache::from_settings(global.no_cache, global.cache_dir);
    const yv::workspace::Workspace* ws_ptr =
        target.workspace.has_value() ? &(*target.workspace) : nullptr;

    yv::lock_ops::LockRequest lreq;
    if (frozen) lreq.mode = yv::lock_ops::LockMode::Frozen;
    else if (locked) lreq.mode = yv::lock_ops::LockMode::Locked;
    else lreq.mode = yv::lock_ops::LockMode::Normal;
    lreq.index_locations = detail::build_index_locations(global.index, ws_ptr);
    lreq.build_options = detail::build_options_from_cli(global.resolver);
    lreq.interpreter = interp;
    lreq.offline = global.offline;
    lreq.resolver_options.universal = true;
    lreq.resolver_options.marker_env = interp.markers();

    yv::client::RegistryClient client(
        yv::client::BaseClient{}, yv::cache::Cache(cache.root()), lreq.index_locations);

    yv::dispatch::BuildDispatchConfig dcfg;
    dcfg.client = &client;
    dcfg.cache = &cache;
    dcfg.interpreter = interp;
    dcfg.python_executable = interp.sys_executable;
    dcfg.index_locations = lreq.index_locations;
    dcfg.build_options = lreq.build_options;
    dcfg.offline = global.offline;
    yv::dispatch::BuildDispatch dispatch(std::move(dcfg));
    auto db = dispatch.make_distribution_database();

    return yv::lock_ops::lock(target, lreq, *db, printer, err);
}

} // namespace

yv::command_support::ExitStatus project_tree(
    const yv::cli::TreeArgs& args,
    const yv::cli::GlobalArgs& global,
    const fs::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err) {
    try {
        const fs::path work_dir = detail::effective_project_dir(global, cwd);
        std::optional<fs::path> script_opt;
        if (!args.script.empty()) {
            script_opt = args.script[0].is_absolute() ? args.script[0] : (work_dir / args.script[0]);
        }

        auto outcome = load_or_lock_for_inspection(
            work_dir, script_opt, args.locked, args.frozen, args.python, global, printer, err);

        if (args.format == yv::cli::TreeFormat::Json) {
            nlohmann::json arr = nlohmann::json::array();
            for (const auto& pkg : outcome.lock.packages) {
                nlohmann::json node;
                node["name"] = pkg.name;
                node["version"] = pkg.version;
                nlohmann::json deps = nlohmann::json::array();
                for (const auto& d : pkg.dependencies) deps.push_back(d.name);
                node["dependencies"] = std::move(deps);
                arr.push_back(std::move(node));
            }
            out << arr.dump(2) << "\n";
            return yv::command_support::ExitStatus::Success;
        }

        yv::lock::TreeOptions topt;
        if (args.depth.has_value()) topt.depth = static_cast<std::size_t>(*args.depth);
        topt.invert = args.invert;
        topt.prune = !args.prune.empty();
        topt.packages = args.package;
        topt.no_dedupe = args.no_dedupe;
        topt.universal = args.universal;
        topt.show_sizes = args.show_sizes;
        topt.extras = args.extra;
        topt.groups = args.group;
        if (!args.no_dev && topt.groups.empty()) {
            topt.groups.push_back("dev");
        }
        if (!args.universal) {
            auto interp = detail::select_base_interpreter(args.python, work_dir);
            topt.marker_env = interp.markers();
        }

        out << yv::lock::render_tree(outcome.lock, topt);
        return yv::command_support::ExitStatus::Success;
    } catch (const std::exception& e) {
        err << "error: " << e.what() << "\n";
        return yv::command_support::ExitStatus::Failure;
    }
}

yv::command_support::ExitStatus project_export(
    const yv::cli::ExportArgs& args,
    const yv::cli::GlobalArgs& global,
    const fs::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err) {
    try {
        const fs::path work_dir = detail::effective_project_dir(global, cwd);
        std::optional<fs::path> script_opt;
        if (args.script.has_value() && !args.script->empty()) {
            script_opt = args.script->is_absolute() ? *args.script : (work_dir / *args.script);
        }

        auto outcome = load_or_lock_for_inspection(
            work_dir, script_opt, args.locked, args.frozen, std::nullopt, global, printer, err);

        yv::lock::ExportOptions eopt;
        eopt.include_hashes = !args.no_hashes;
        eopt.include_header = !args.no_header;
        eopt.include_annotations = !args.no_annotate;
        eopt.include_dev = !args.no_dev;
        eopt.include_optional = args.all_extras || !args.extra.empty();
        eopt.extras = args.extra;
        eopt.groups = args.group;
        eopt.no_emit_project = args.no_emit_project;
        eopt.no_emit_workspace = args.no_emit_workspace;
        eopt.frozen = args.frozen;

        std::string rendered;
        switch (args.format) {
            case yv::cli::ExportFormat::Pylock:
                eopt.format = yv::lock::ExportFormat::PylockToml;
                rendered = yv::lock::export_pylock_toml(outcome.lock, eopt);
                break;
            case yv::cli::ExportFormat::CycloneDx15:
                eopt.format = yv::lock::ExportFormat::CycloneDxJson;
                rendered = yv::lock::export_cyclonedx(outcome.lock, eopt);
                break;
            case yv::cli::ExportFormat::RequirementsTxt:
            default:
                eopt.format = yv::lock::ExportFormat::RequirementsTxt;
                rendered = yv::lock::export_requirements_txt(outcome.lock, eopt);
                break;
        }

        if (args.output_file.has_value() && !args.output_file->empty()) {
            fs::path out_path = args.output_file->is_absolute() ? *args.output_file
                                                                : (work_dir / *args.output_file);
            yv::fs_util::write_atomic(out_path, rendered);
        } else {
            out << rendered;
        }
        return yv::command_support::ExitStatus::Success;
    } catch (const std::exception& e) {
        err << "error: " << e.what() << "\n";
        return yv::command_support::ExitStatus::Failure;
    }
}

yv::command_support::ExitStatus project_audit(
    const yv::cli::AuditArgs& args,
    const yv::cli::GlobalArgs& global,
    const fs::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err) {
    try {
        const fs::path work_dir = detail::effective_project_dir(global, cwd);
        auto outcome = load_or_lock_for_inspection(
            work_dir, std::nullopt, args.locked, args.frozen, args.python, global, printer, err);

        auto cache = yv::cache::Cache::from_settings(global.no_cache, global.cache_dir);

        yv::audit_ops::AuditOptions aopts;
        switch (args.output_format) {
            case yv::cli::AuditOutputFormat::Json:
                aopts.output_format = yv::audit::AuditOutputFormat::Json;
                break;
            case yv::cli::AuditOutputFormat::Sarif:
                aopts.output_format = yv::audit::AuditOutputFormat::Sarif;
                break;
            case yv::cli::AuditOutputFormat::Text:
            default:
                aopts.output_format = yv::audit::AuditOutputFormat::Text;
                break;
        }
        aopts.service_url = args.service_url;
        aopts.offline = global.offline;
        aopts.use_cache = !global.no_cache;
        aopts.artifact_path = outcome.lock_path;
        aopts.root_dir = work_dir;
        aopts.extras = args.extra;
        aopts.groups = args.group;
        for (const auto& ig : args.ignore_vulnerability) {
            auto vid = yv::audit::VulnerabilityID::parse(ig);
            if (args.ignore_unfixed) {
                aopts.ignore_until_fixed.push_back(std::move(vid));
            } else {
                aopts.ignore.push_back(std::move(vid));
            }
        }

        auto audit_res = yv::audit_ops::audit_lock(outcome.lock, aopts, cache);
        return yv::audit_ops::render_audit_outcome(audit_res, aopts, printer, out, err);
    } catch (const std::exception& e) {
        err << "error: " << e.what() << "\n";
        return yv::command_support::ExitStatus::Failure;
    }
}

yv::command_support::ExitStatus project_format(
    const yv::cli::FormatArgs& args,
    const yv::cli::GlobalArgs& global,
    const fs::path& cwd,
    const yv::command_support::Printer& /*printer*/,
    std::ostream& out,
    std::ostream& err) {
    try {
        const fs::path work_dir = detail::effective_project_dir(global, cwd);
        auto cache = yv::cache::Cache::from_settings(global.no_cache, global.cache_dir);

        // Ищем уже установленный управляемый бинарь `ruff` в кэше yv или в PATH.
        std::string ruff_exe;
        if (auto cached_ruff = yv::bin_install::find_installed_binary(cache, yv::bin_install::Binary::Ruff);
            cached_ruff.has_value()) {
            ruff_exe = cached_ruff->string();
        } else {
            ruff_exe = "ruff";
        }

        std::vector<std::string> argv = {ruff_exe, "format"};
        if (args.show_version) {
            argv = {ruff_exe, "--version"};
        } else {
            if (args.check) argv.push_back("--check");
            if (args.diff) argv.push_back("--diff");
            for (const auto& p : args.paths) {
                argv.push_back(p.string());
            }
        }

        yv::unix_util::SubprocessOptions sopts;
        sopts.cwd = work_dir;
        sopts.capture_stdout = false;
        sopts.capture_stderr = false;
        auto res = yv::unix_util::run_subprocess(argv, sopts);
        if (res.exec_failed) {
            err << "error: `ruff` executable not found (install ruff or run `yv tool install ruff`)\n";
            return yv::command_support::ExitStatus::Failure;
        }
        (void)out;
        return yv::command_support::ExitStatus::external(
            static_cast<std::uint8_t>(res.exit_code & 0xFF));
    } catch (const std::exception& e) {
        err << "error: " << e.what() << "\n";
        return yv::command_support::ExitStatus::Failure;
    }
}

} // namespace yv::project_cmd
