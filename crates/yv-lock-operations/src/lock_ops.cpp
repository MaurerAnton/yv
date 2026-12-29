// yv-lock-operations: обнаружение цели, валидация и машина состояний операции `lock()`.

#include "yv/lock_operations.hpp"

#include <filesystem>
#include <ostream>
#include <system_error>

namespace yv::lock_ops {

namespace fs = std::filesystem;

LockTarget LockTarget::from_workspace(yv::workspace::Workspace ws) {
    LockTarget target;
    target.kind = Kind::Workspace;
    target.root_dir = ws.root();
    target.lock_path = ws.root() / "uv.lock";
    target.workspace = std::move(ws);
    return target;
}

LockTarget LockTarget::from_script(yv::scripts::Pep723Script script) {
    LockTarget target;
    target.kind = Kind::Script;
    target.root_dir = script.path.parent_path();
    target.lock_path = fs::path(script.path.string() + ".lock");
    target.script = std::move(script);
    return target;
}

std::vector<yv::lock::RootRequirement> LockTarget::root_requirements() const {
    std::vector<yv::lock::RootRequirement> roots;
    if (kind == Kind::Workspace && workspace.has_value()) {
        for (const auto& [pkg_name, member] : workspace->packages()) {
            yv::lock::RootRequirement rr;
            rr.name = pkg_name.normalized();
            if (member.metadata.has_value()) {
                rr.version = member.metadata->version;
                for (const auto& dep_str : member.metadata->dependencies) {
                    try {
                        rr.dependencies.push_back(yv::Requirement::parse(dep_str).name);
                    } catch (...) {
                        rr.dependencies.push_back(dep_str);
                    }
                }
                for (const auto& [ex_name, deps] : member.metadata->optional_dependencies) {
                    if (!deps.empty()) {
                        rr.optional_dependencies.push_back(ex_name.as_str());
                    }
                }
            }
            if (member.pyproject_toml.dependency_groups.has_value()) {
                for (const auto& [grp_name, specs] : member.pyproject_toml.dependency_groups->entries) {
                    bool has_req = false;
                    for (const auto& sp : specs) {
                        if (sp.kind == yv::pypi::DependencyGroupSpecifier::Kind::Requirement) {
                            has_req = true;
                            break;
                        }
                    }
                    if (has_req) {
                        rr.dev_dependencies.push_back(grp_name.as_str());
                    }
                }
            }
            roots.push_back(std::move(rr));
        }
    }
    return roots;
}

std::optional<std::string> LockTarget::requires_python() const {
    if (kind == Kind::Workspace && workspace.has_value()) {
        if (auto rp = workspace->pyproject_toml().requires_python(); rp.has_value()) {
            return rp;
        }
        for (const auto& [_, member] : workspace->packages()) {
            if (auto rp = member.requires_python(); rp.has_value()) {
                return rp;
            }
        }
    } else if (kind == Kind::Script && script.has_value()) {
        if (script->metadata.requires_python.has_value() &&
            !script->metadata.requires_python->empty()) {
            return script->metadata.requires_python;
        }
        if (!script->metadata.python_version.empty()) {
            return script->metadata.python_version;
        }
    }
    return std::nullopt;
}

std::map<std::string, fs::path> LockTarget::local_packages() const {
    std::map<std::string, fs::path> locals;
    if (kind == Kind::Workspace && workspace.has_value()) {
        for (const auto& [pkg_name, member] : workspace->packages()) {
            locals[pkg_name.normalized()] = member.root_dir;
        }
    }
    return locals;
}

yv::resolver::Manifest LockTarget::build_manifest(const yv::resolver::Preferences& prefs) const {
    yv::resolver::Manifest manifest;
    manifest.preferences = prefs;

    if (auto rp_str = requires_python(); rp_str.has_value() && !rp_str->empty()) {
        if (auto rp = yv::dist::RequiresPython::try_from_str(*rp_str)) {
            manifest.python_requirement.requires_python = *rp;
        }
    }

    auto add_dep_str = [&](const std::string& raw) {
        try {
            auto req = yv::Requirement::parse(raw);
            manifest.requirements.emplace_back(std::move(req), yv::dist::RequirementSource{}, raw);
        } catch (...) {
        }
    };

    if (kind == Kind::Workspace && workspace.has_value()) {
        for (const auto& [_, member] : workspace->packages()) {
            if (member.metadata.has_value()) {
                for (const auto& dep : member.metadata->dependencies) {
                    add_dep_str(dep);
                }
                for (const auto& [_, deps] : member.metadata->optional_dependencies) {
                    for (const auto& dep : deps) {
                        add_dep_str(dep);
                    }
                }
            }
            if (member.pyproject_toml.dependency_groups.has_value()) {
                for (const auto& [_, specs] : member.pyproject_toml.dependency_groups->entries) {
                    for (const auto& sp : specs) {
                        if (sp.kind == yv::pypi::DependencyGroupSpecifier::Kind::Requirement) {
                            add_dep_str(sp.requirement_str);
                        }
                    }
                }
            }
        }
    } else if (kind == Kind::Script && script.has_value()) {
        for (const auto& dep : script->metadata.dependencies) {
            add_dep_str(dep);
        }
    }

    return manifest;
}

LockTarget discover_lock_target(const fs::path& cwd,
                                const std::optional<fs::path>& script_path) {
    if (script_path.has_value()) {
        auto parsed = yv::scripts::Pep723Script::from_path(*script_path);
        if (!parsed.ok()) {
            throw LockOpError(LockOpError::Kind::NoWorkspaceOrScript, parsed.error().message);
        }
        if (!parsed.value().has_value()) {
            throw LockOpError(
                LockOpError::Kind::NoWorkspaceOrScript,
                "Script `" + script_path->string() + "` does not contain PEP 723 metadata");
        }
        return LockTarget::from_script(std::move(*parsed.value()));
    }

    auto ws = yv::workspace::Workspace::try_discover(cwd);
    if (!ws.has_value()) {
        throw LockOpError(
            LockOpError::Kind::NoWorkspaceOrScript,
            "No `pyproject.toml` found in current directory or any parent directory");
    }
    return LockTarget::from_workspace(std::move(*ws));
}

std::optional<yv::lock::Lock> read_existing_lock(const fs::path& lock_path) {
    std::error_code ec;
    if (!fs::exists(lock_path, ec) || ec) {
        return std::nullopt;
    }
    try {
        return yv::lock::read_lock_file(lock_path);
    } catch (const yv::lock::LockParseError& e) {
        throw LockOpError(LockOpError::Kind::InvalidLockfile, e.what());
    }
}

bool validate_lock(const yv::lock::Lock& lock, const LockTarget& target) {
    std::vector<std::string> script_reqs;
    if (target.kind == LockTarget::Kind::Script && target.script.has_value()) {
        script_reqs = target.script->metadata.dependencies;
    }
    return lock.satisfies(target.root_requirements(), target.requires_python(), script_reqs);
}

LockOutcome lock(
    const LockTarget& target,
    const LockRequest& request,
    yv::dist::DistributionDatabase& db,
    const yv::command_support::Printer& printer,
    std::ostream& err) {
    auto existing = read_existing_lock(target.lock_path);

    LockOutcome outcome;
    outcome.lock_path = target.lock_path;
    outcome.existed_before = existing.has_value();

    // 1. Режим Frozen: возвращаем существующий lock-файл без сети и проверок.
    if (request.mode == LockMode::Frozen) {
        if (!existing.has_value()) {
            throw LockOpError(
                LockOpError::Kind::MissingLockfile,
                "Unable to lock due to lack of lockfile (`" + target.lock_path.string() +
                    "`), but `--frozen` was passed");
        }
        outcome.lock = std::move(*existing);
        outcome.updated = false;
        return outcome;
    }

    // 2. Режим Locked / Check: существующий lock-файл обязан существовать и быть актуальным.
    if (request.mode == LockMode::Locked || request.mode == LockMode::Check) {
        if (!existing.has_value()) {
            throw LockOpError(
                LockOpError::Kind::MissingLockfile,
                "Lockfile `" + target.lock_path.string() + "` does not exist; run `yv lock` first");
        }
        if (!validate_lock(*existing, target)) {
            throw LockOpError(
                LockOpError::Kind::OutOfDate,
                "The lockfile at `" + target.lock_path.string() +
                    "` needs to be updated, but `--locked` / `--check` was provided");
        }
        outcome.lock = std::move(*existing);
        outcome.updated = false;
        return outcome;
    }

    // 3. Режимы Normal / DryRun: выполняем разрешение с предпочтениями из старого lock-файла.
    yv::resolver::Preferences prefs;
    if (existing.has_value()) {
        prefs = yv::resolve_ops::preferences_from_lock(
            *existing, request.upgrade_all, request.upgrade_packages);
    }

    yv::resolve_ops::ResolveRequest res_req;
    res_req.manifest = target.build_manifest(prefs);
    res_req.resolver_options = request.resolver_options;
    res_req.index_locations = request.index_locations;
    res_req.build_options = request.build_options;
    res_req.interpreter = request.interpreter;
    res_req.local_packages = target.local_packages();
    res_req.offline = request.offline;

    yv::resolve_ops::ResolveOutcome resolved;
    try {
        resolved = yv::resolve_ops::resolve(res_req, db, printer, err);
    } catch (const std::exception& e) {
        throw LockOpError(LockOpError::Kind::ResolutionFailed, e.what());
    }

    yv::lock::Lock new_lock = build_lock_from_resolution(
        resolved.graph, resolved.catalog, target, request);

    outcome.diff = diff_locks(existing, new_lock);

    const std::string new_toml = yv::lock::serialize_lock_toml(new_lock);
    const std::string old_toml = existing.has_value()
                                     ? yv::lock::serialize_lock_toml(*existing)
                                     : std::string{};
    const bool changed = !existing.has_value() || (new_toml != old_toml);

    print_lock_diff(outcome.diff, request.mode == LockMode::DryRun, printer, err);

    if (request.mode == LockMode::Normal && changed) {
        yv::lock::write_lock_file_atomic(target.lock_path, new_lock);
        outcome.updated = true;
    } else {
        outcome.updated = false;
    }

    outcome.lock = std::move(new_lock);
    return outcome;
}

} // namespace yv::lock_ops
