#include "yv/python.hpp"
#include <iostream>
#include <string>
#include <vector>

namespace yv {

int cmd_python_dir(const std::vector<std::string>&) {
    auto root = yv::python::PythonManager::install_root();
    std::cout << root.string() << std::endl;

    auto installed = yv::python::PythonManager().list_installed();
    if (!installed.empty()) {
        std::cout << "\nInstalled versions:\n";
        for (const auto& inst : installed) {
            std::cout << "  " << inst.version.to_string() << "\n";
        }
    }
    return 0;
}

} // namespace yv
