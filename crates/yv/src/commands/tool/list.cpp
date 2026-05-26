#include "../pip/pip_impl.hpp"
#include <iostream>
#include <string>
#include <vector>

namespace yv {

int cmd_tool_list(const std::vector<std::string>&) {
    std::cout << "Installed tools:\n";
    auto sp = pip_impl::find_site_packages();
    auto pkgs = pip_impl::scan_installed(sp);
    for (const auto& p : pkgs)
        std::cout << "  " << p.name << " " << p.version << "\n";
    return 0;
}

} // namespace yv
