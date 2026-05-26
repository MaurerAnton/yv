#include "yv/python.hpp"
#include <iostream>
#include <string>
#include <vector>
#include <algorithm>

namespace yv {

int cmd_python_list(const std::vector<std::string>& args) {
    bool all = false;
    for (const auto& a : args) {
        if (a == "--all-versions" || a == "-a") all = true;
    }

    yv::python::PythonManager mgr;

    // System interpreters from PATH
    std::cout << "Python interpreters in PATH:\n";
    auto sys_interpreters = mgr.find_all();
    if (sys_interpreters.empty()) {
        std::cout << "  (none found in PATH)\n";
    } else {
        for (const auto& info : sys_interpreters) {
            std::cout << "  " << info.implementation << " "
                      << info.version.to_string()
                      << " -> " << info.path << "\n";
        }
    }

    // Managed installations
    auto installed = mgr.list_installed();
    if (!installed.empty()) {
        std::cout << "\nManaged Python installations:\n";
        for (const auto& inst : installed) {
            std::cout << "  " << inst.implementation << " "
                      << inst.version.to_string()
                      << " -> " << inst.path << "\n";
        }
    }

    // System Python from from_system as fallback
    auto sys = yv::python::InterpreterInfo::from_system();
    if (sys) {
        std::cout << "\nSystem default: " << sys->implementation << " "
                  << sys->version.to_string() << "\n";
        std::cout << "  Path: " << sys->path << "\n";
        std::cout << "  Prefix: " << sys->prefix << "\n";
    }

    return 0;
}

} // namespace yv
