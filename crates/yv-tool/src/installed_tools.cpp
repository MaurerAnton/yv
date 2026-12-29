// Реализация InstalledTools (порт uv-tool/src/lib.rs).
#include "yv/tool/installed_tools.hpp"

#include "yv/dirs.hpp"
#include "yv/fs.hpp"
#include "yv/state.hpp"
#include "yv/static.hpp"
#include "yv/warnings.hpp"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <system_error>

namespace yv::tool {
namespace {

/// Прочитать непустую переменную окружения.
std::optional<std::string> env_non_empty(std::string_view name) {
    const char* val = std::getenv(std::string(name).c_str());
    if (!val || val[0] == '\0') return std::nullopt;
    return std::string(val);
}

/// Нормализовать путь для сравнения целей симлинка.
std::filesystem::path normalized_canonical_or_lexical(const std::filesystem::path& p) {
    std::error_code ec;
    auto canon = std::filesystem::weakly_canonical(p, ec);
    if (!ec) return canon;
    return p.lexically_normal();
}

/// Создать директорию и, на Unix, исполняемый скрипт-симлинк в `dest`, указывающий на `source`.
bool create_entrypoint_link(const std::filesystem::path& source,
                            const std::filesystem::path& dest,
                            std::string& error_out) {
    std::error_code ec;
    std::filesystem::create_directories(dest.parent_path(), ec);
    if (ec) {
        error_out = "Failed to create directory `" + dest.parent_path().string() +
                    "`: " + ec.message();
        return false;
    }

    // Если уже существует — удаляем перед созданием нового симлинка.
    if (std::filesystem::exists(dest, ec) || std::filesystem::is_symlink(dest, ec)) {
        std::filesystem::remove(dest, ec);
        if (ec) {
            error_out = "Failed to remove existing entrypoint `" + dest.string() +
                        "`: " + ec.message();
            return false;
        }
    }

    std::filesystem::create_symlink(source, dest, ec);
    if (ec) {
        error_out = "Failed to create symlink `" + dest.string() + "` -> `" +
                    source.string() + "`: " + ec.message();
        return false;
    }
    return true;
}

} // namespace

InstalledTools InstalledTools::from_path(std::filesystem::path root) {
    std::error_code ec;
    auto abs = std::filesystem::absolute(root, ec);
    if (!ec) {
        return InstalledTools(abs.lexically_normal());
    }
    return InstalledTools(std::move(root));
}

InstalledTools InstalledTools::from_settings() {
    if (auto dir = env_non_empty(yv::statics::EnvVars::UV_TOOL_DIR)) {
        return from_path(std::filesystem::path(*dir));
    }
    if (auto legacy = env_non_empty(yv::statics::EnvVars::YV_TOOLS_DIR)) {
        return from_path(std::filesystem::path(*legacy));
    }
    auto store = yv::state::StateStore::from_settings();
    return from_path(store.bucket(yv::state::StateBucket::Tools));
}

InstalledTools InstalledTools::init() const {
    std::error_code ec;
    std::filesystem::create_directories(root_, ec);
    if (ec) {
        throw ReceiptError(ReceiptError::Kind::Io,
                           "Failed to create tools directory `" + root_.string() +
                               "`: " + ec.message());
    }

    auto gitignore = root_ / ".gitignore";
    std::error_code exists_ec;
    if (!std::filesystem::exists(gitignore, exists_ec)) {
        std::ofstream out(gitignore, std::ios::binary);
        if (out) {
            out << "*";
        }
    }
    return *this;
}

std::filesystem::path InstalledTools::tool_dir(const yv::PackageName& name) const {
    return root_ / name.as_str();
}

std::filesystem::path InstalledTools::bin_dir() const {
    if (auto dir = env_non_empty(yv::statics::EnvVars::UV_TOOL_BIN_DIR)) {
        return std::filesystem::path(*dir);
    }
    if (auto dir = yv::dirs::user_executable_directory(
            std::string(yv::statics::EnvVars::UV_TOOL_BIN_DIR))) {
        return *dir;
    }
    auto home = yv::dirs::home();
    if (!home.empty()) {
        return home / ".local" / "bin";
    }
    return root_ / "bin";
}

std::vector<std::pair<yv::PackageName, std::variant<Tool, std::string>>>
InstalledTools::tools() const {
    std::vector<std::pair<yv::PackageName, std::variant<Tool, std::string>>> result;
    std::error_code ec;
    if (!std::filesystem::exists(root_, ec)) {
        return result;
    }

    std::vector<std::filesystem::path> dirs;
    for (const auto& entry : std::filesystem::directory_iterator(root_, ec)) {
        if (ec) break;
        std::error_code isdir_ec;
        if (entry.is_directory(isdir_ec) && !isdir_ec) {
            dirs.push_back(entry.path());
        }
    }
    std::sort(dirs.begin(), dirs.end());

    for (const auto& dir : dirs) {
        const std::string dir_name = dir.filename().string();
        auto parsed = yv::PackageName::try_parse(dir_name);
        if (!parsed) {
            yv::warn_user("Ignoring tool directory `" + dir.string() +
                          "` with an invalid package name; move it outside the tool directory, "
                          "or remove it if no longer needed");
            continue;
        }
        const auto& pkg = *parsed;
        auto receipt_path = dir / "uv-receipt.toml";
        if (!std::filesystem::exists(receipt_path, ec)) {
            result.emplace_back(pkg, std::string("Missing uv-receipt.toml at `" +
                                                 receipt_path.string() + "`"));
            continue;
        }
        try {
            ToolReceipt receipt = ToolReceipt::from_path(receipt_path);
            Tool tool;
            tool.name = pkg.as_str();
            tool.environment_path = dir;
            tool.entrypoints = receipt.tool.entrypoints;
            tool.python_version = receipt.tool.python.value_or("");
            tool.receipt = std::move(receipt);
            result.emplace_back(pkg, std::move(tool));
        } catch (const std::exception& ex) {
            result.emplace_back(pkg, std::string(ex.what()));
        }
    }
    return result;
}

std::vector<Tool> InstalledTools::list_tools() const {
    std::vector<Tool> valid;
    for (const auto& [pkg, val] : tools()) {
        (void)pkg;
        if (std::holds_alternative<Tool>(val)) {
            valid.push_back(std::get<Tool>(val));
        }
    }
    return valid;
}

std::optional<ToolReceipt> InstalledTools::get_tool_receipt(const yv::PackageName& name) const {
    auto path = tool_dir(name) / "uv-receipt.toml";
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        return std::nullopt;
    }
    return ToolReceipt::from_path(path);
}

std::optional<Tool> InstalledTools::get_tool(const yv::PackageName& name) const {
    auto receipt = get_tool_receipt(name);
    if (!receipt) return std::nullopt;
    Tool tool;
    tool.name = name.as_str();
    tool.environment_path = tool_dir(name);
    tool.entrypoints = receipt->tool.entrypoints;
    tool.python_version = receipt->tool.python.value_or("");
    tool.receipt = std::move(*receipt);
    return tool;
}

yv::fs_util::LockedFile InstalledTools::lock() const {
    std::error_code ec;
    if (!std::filesystem::exists(root_, ec)) {
        std::filesystem::create_directories(root_, ec);
    }
    return yv::fs_util::LockedFile::acquire(root_ / ".lock",
                                            yv::fs_util::LockedFileMode::Exclusive,
                                            root_.string());
}

yv::virtualenv::VirtualEnvironment InstalledTools::create_environment(
    const yv::PackageName& name,
    const yv::python::Interpreter& interpreter) const {
    const auto env_path = tool_dir(name);

    // Удаляем существующее окружение перед созданием нового.
    std::error_code ec;
    if (std::filesystem::exists(env_path, ec)) {
        try {
            yv::fs_util::remove_virtualenv(env_path);
        } catch (const std::exception& ex) {
            throw ReceiptError(ReceiptError::Kind::Io,
                               "Failed to remove existing tool environment `" +
                                   env_path.string() + "`: " + ex.what());
        }
    }

    yv::virtualenv::VenvCreateOptions opts;
    opts.location = env_path;
    opts.python_executable = interpreter.sys_executable;
    opts.prompt = yv::virtualenv::Prompt::none();
    opts.seed = yv::virtualenv::Seed::Disabled;
    opts.on_existing = yv::virtualenv::OnExisting::remove(
        yv::virtualenv::RemovalReason::managed_environment());
    return yv::virtualenv::VirtualEnvironment::create(opts);
}

void InstalledTools::add_tool_receipt(const yv::PackageName& name,
                                      const ToolReceipt& receipt) const {
    const auto dir = tool_dir(name);
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (ec) {
        throw ReceiptError(ReceiptError::Kind::Io,
                           "Failed to create directory `" + dir.string() +
                               "`: " + ec.message());
    }

    const std::string content = receipt.to_toml();
    const auto path = dir / "uv-receipt.toml";
    std::error_code write_ec;
    if (!yv::fs_util::write_atomic_sync(path, content, &write_ec)) {
        throw ReceiptError(ReceiptError::Kind::Io,
                           "Failed to write `" + path.string() +
                               "`: " + write_ec.message());
    }
}

void InstalledTools::add_tool_receipt(const yv::PackageName& name, const ToolSpec& spec) const {
    add_tool_receipt(name, ToolReceipt::from_tool(spec));
}

void InstalledTools::remove_environment(const yv::PackageName& name) const {
    const auto env_path = tool_dir(name);
    std::error_code ec;
    if (!std::filesystem::exists(env_path, ec)) {
        return;
    }
    yv::fs_util::remove_virtualenv(env_path);
}

EntrypointInstallResult InstalledTools::install_entrypoints(
    const std::string& tool_env,
    const std::filesystem::path& bin_dir,
    const std::vector<ToolEntrypoint>& entrypoints,
    bool force) const {
    (void)tool_env;
    EntrypointInstallResult res;
    const auto norm_bin = normalized_canonical_or_lexical(bin_dir);
    if (std::find(known_bin_dirs_.begin(), known_bin_dirs_.end(), norm_bin) ==
        known_bin_dirs_.end()) {
        known_bin_dirs_.push_back(norm_bin);
    }

    for (const auto& ep : entrypoints) {
        if (ep.name.empty()) continue;
        auto dest = norm_bin / ep.name;
        std::error_code ec;

        // Проверка конфликта с уже существующим файлом/симлинком в bin_dir.
        if ((std::filesystem::exists(dest, ec) || std::filesystem::is_symlink(dest, ec))) {
            bool same_target = false;
            if (std::filesystem::is_symlink(dest, ec)) {
                auto target = std::filesystem::read_symlink(dest, ec);
                if (!ec) {
                    auto resolved_target = normalized_canonical_or_lexical(
                        target.is_absolute() ? target : dest.parent_path() / target);
                    auto expected_target = normalized_canonical_or_lexical(ep.install_path);
                    same_target = (resolved_target == expected_target);
                }
            }
            if (!same_target && !force) {
                res.conflicts.push_back(
                    "Entrypoint `" + ep.name + "` conflicts with an existing executable at `" +
                    dest.string() + "`");
                continue;
            }
        }

        std::string err;
        if (!create_entrypoint_link(ep.install_path, dest, err)) {
            res.errors.push_back(std::move(err));
            continue;
        }
        res.installed.push_back(dest);
    }
    return res;
}

std::vector<std::string> InstalledTools::remove_entrypoints(
    const std::vector<ToolEntrypoint>& entrypoints) const {
    std::vector<std::string> removed;
    std::vector<std::filesystem::path> search_dirs = known_bin_dirs_;
    const auto default_bin = normalized_canonical_or_lexical(bin_dir());
    if (!default_bin.empty() &&
        std::find(search_dirs.begin(), search_dirs.end(), default_bin) == search_dirs.end()) {
        search_dirs.push_back(default_bin);
    }

    for (const auto& ep : entrypoints) {
        if (ep.name.empty()) continue;
        std::error_code ec;
        const auto expected_target = normalized_canonical_or_lexical(ep.install_path);

        // Проверяем все известные каталоги bin_dir на наличие симлинка `dir / ep.name`,
        // указывающего на `ep.install_path`.
        for (const auto& dir : search_dirs) {
            const auto link_path = dir / ep.name;
            if (!std::filesystem::is_symlink(link_path, ec)) continue;
            auto target = std::filesystem::read_symlink(link_path, ec);
            if (ec) continue;
            auto resolved_target = normalized_canonical_or_lexical(
                target.is_absolute() ? target : link_path.parent_path() / target);
            if (resolved_target == expected_target) {
                std::filesystem::remove(link_path, ec);
                if (!ec) removed.push_back(link_path.string());
            }
        }

        // Если сам `ep.install_path` является симлинком — также удаляем его.
        if (std::filesystem::is_symlink(ep.install_path, ec)) {
            std::filesystem::remove(ep.install_path, ec);
            if (!ec) removed.push_back(ep.install_path.string());
        }
    }
    return removed;
}

} // namespace yv::tool
