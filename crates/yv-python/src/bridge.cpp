// yv-python: мост между обратно совместимым фасадом PythonManager и новыми крейтами
// (yv_python_interpreter, yv_python_managed, yv_python_discovery)

#include "yv/python.hpp"
#include "yv/python_discovery.hpp"
#include "yv/python_interpreter.hpp"
#include "yv/python_managed.hpp"
#include "yv/python_types.hpp"

#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace yv::python::bridge {

BridgeInterpreter to_bridge(const Interpreter& interp) {
    BridgeInterpreter out;
    out.path = interp.sys_executable.string();
    out.major = interp.python_major;
    out.minor = interp.python_minor;
    out.patch = interp.python_patch;
    if (interp.python_prerelease) {
        out.prerelease = interp.python_prerelease->to_string();
    }
    out.implementation = interp.implementation_name;
    out.arch = interp.platform_machine;
    out.os = interp.sys_platform;
    out.prefix = interp.sys_prefix.string();
    out.site_packages = interp.purelib.string();
    return out;
}

std::optional<BridgeInterpreter> query_interpreter(const std::filesystem::path& exe) {
    auto res = Interpreter::query(exe, PythonSource::ProvidedPath);
    if (auto* interp = std::get_if<Interpreter>(&res)) {
        return to_bridge(*interp);
    }
    return std::nullopt;
}

std::optional<BridgeInterpreter> find_default_interpreter() {
    if (auto interp = Interpreter::find_default_python()) {
        return to_bridge(*interp);
    }
    return std::nullopt;
}

std::vector<BridgeInterpreter> find_all_interpreters() {
    std::vector<BridgeInterpreter> out;
    for (const auto& interp : Interpreter::find_all_interpreters()) {
        out.push_back(to_bridge(interp));
    }
    return out;
}

std::optional<BridgeInterpreter> discover_python(const std::string& version_spec) {
    PythonRequest req = version_spec.empty()
        ? PythonRequest::make_default()
        : PythonRequest::parse(version_spec);
    auto disc = PythonDiscovery::from_settings_or_default(
        PythonPreference::Managed, PythonDownloads::Manual);
    auto res = disc.find(req);
    if (auto* interp = std::get_if<Interpreter>(&res)) {
        return to_bridge(*interp);
    }
    return std::nullopt;
}

std::vector<std::pair<std::string, std::string>> list_managed_installations(
    const std::string& root) {
    std::vector<std::pair<std::string, std::string>> out;
    ManagedPythonInstallations reg = ManagedPythonInstallations::from_settings_or_default(
        root.empty() ? std::nullopt : std::optional<std::filesystem::path>(root));
    for (const auto& inst : reg.find_all()) {
        out.emplace_back(inst.key().to_string(), inst.root().string());
    }
    return out;
}

bool remove_managed_installation(const std::string& root, const std::string& dir_name) {
    ManagedPythonInstallations reg = ManagedPythonInstallations::from_settings_or_default(
        root.empty() ? std::nullopt : std::optional<std::filesystem::path>(root));
    auto parsed = PythonInstallationKey::parse(dir_name);
    if (auto* key = std::get_if<PythonInstallationKey>(&parsed)) {
        auto inst = reg.find_key(*key);
        if (inst) {
            return reg.remove(*inst);
        }
        // Попробовать удалить каталог по пути
        ManagedPythonInstallation raw(*key, reg.root() / dir_name);
        return reg.remove(raw);
    }
    // Legacy путь: каталог по имени версии (например "3.12.1")
    std::error_code ec;
    auto target = reg.root() / dir_name;
    if (!std::filesystem::exists(target, ec) || ec) return false;
    std::filesystem::remove_all(target, ec);
    return !ec;
}

} // namespace yv::python::bridge
