// Реализация обратной совместимости прежнего API yv::tool и вспомогательных обёрток.
#include "yv/tool.hpp"

#include "yv/fs.hpp"
#include "yv/normalize.hpp"
#include "yv/tool/installed_tools.hpp"
#include "yv/virtualenv.hpp"

#include <system_error>

namespace yv::tool {

std::filesystem::path tools_dir() {
    return InstalledTools::from_settings().root();
}

std::vector<ToolEntry> list_installed() {
    std::vector<ToolEntry> result;
    InstalledTools tools_mgr = InstalledTools::from_settings();
    for (const auto& [pkg, val] : tools_mgr.tools()) {
        ToolEntry entry;
        entry.name = pkg.as_str();
        entry.install_path = tools_mgr.tool_dir(pkg).string();
        if (std::holds_alternative<Tool>(val)) {
            const auto& tool = std::get<Tool>(val);
            if (!tool.requirements().empty()) {
                entry.package = tool.requirements().front();
            }
            if (!tool.entrypoints.empty()) {
                entry.entry_point = tool.entrypoints.front().name;
            }
            entry.version = tool.python_version;
        }
        result.push_back(std::move(entry));
    }
    return result;
}

bool install(const std::string& package) {
    auto pkg = yv::PackageName::try_parse(package);
    if (!pkg) {
        pkg = yv::PackageName(package);
    }
    auto d = tools_dir() / pkg->as_str();
    std::error_code ec;
    std::filesystem::create_directories(d, ec);
    if (ec) return false;

    yv::virtualenv::VenvOptions opts;
    opts.path = d.string();
    opts.with_pip = true;
    return yv::virtualenv::create_venv(opts) == 0;
}

bool uninstall(const std::string& package) {
    auto pkg = yv::PackageName::try_parse(package);
    if (!pkg) {
        pkg = yv::PackageName(package);
    }
    auto d = tools_dir() / pkg->as_str();
    std::error_code ec;
    if (!std::filesystem::exists(d, ec)) return false;
    std::filesystem::remove_all(d, ec);
    return !ec;
}

} // namespace yv::tool
