#include <iostream>
#include <string>
#include <vector>

namespace yv {

int cmd_project_format(const std::vector<std::string>& args) {
    (void)args;
    std::cout << "Formatting: install ruff first.\n";
    std::cout << "  yv tool run ruff format .\n";
    return 0;
}

} // namespace yv
