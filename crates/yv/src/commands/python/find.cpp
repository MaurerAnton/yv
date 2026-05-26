#include "yv/python.hpp"
#include <iostream>
#include <string>
#include <vector>

namespace yv {

int cmd_python_find(const std::vector<std::string>& args) {
    std::string version_spec;
    for (size_t i = 0; i < args.size(); ++i) {
        if (!args[i].starts_with("-")) {
            version_spec = args[i];
        }
    }

    yv::python::PythonManager mgr;
    yv::python::PythonRequest req;
    if (!version_spec.empty()) {
        req.version_spec = version_spec;
    }

    auto result = mgr.find(req);
    if (result) {
        std::cout << result->implementation << " "
                  << result->version.to_string() << "\n";
        std::cout << "  Path: " << result->path << "\n";
        std::cout << "  Prefix: " << result->prefix << "\n";
        std::cout << "  Site-packages: " << result->site_packages << "\n";
        return 0;
    }

    // Fallback: scan PATH manually
    auto all = mgr.find_all();
    for (const auto& info : all) {
        if (!version_spec.empty()) {
            if (req.matches(info.version)) {
                std::cout << info.path << "\n";
                return 0;
            }
        } else {
            std::cout << info.path << " ("
                      << info.version.to_string() << ")\n";
            return 0;
        }
    }

    std::cerr << "No Python interpreter found";
    if (!version_spec.empty()) {
        std::cerr << " matching '" << version_spec << "'";
    }
    std::cerr << ".\n";
    return 1;
}

} // namespace yv
