#include <iostream>
#include <string>
#include <vector>
#include <filesystem>
#include <algorithm>

namespace yv {

int cmd_clean(const std::vector<std::string>& args) {
    namespace fs = std::filesystem;

    // Default patterns to clean
    std::vector<std::string> patterns = {
        "__pycache__",
        "*.pyc",
        "*.pyo",
        ".pytest_cache",
        ".mypy_cache",
        ".ruff_cache",
        "*.egg-info",
        "dist",
        "build",
        ".venv",
        "*.so",
    };

    // Parse custom paths from args
    std::vector<std::string> paths;
    for (const auto& a : args) {
        if (a.starts_with("--")) continue;
        paths.push_back(a);
    }
    if (paths.empty()) paths.push_back(".");

    size_t cleaned = 0;

    for (const auto& root_path : paths) {
        if (!fs::exists(root_path)) {
            std::cerr << "Path does not exist: " << root_path << std::endl;
            continue;
        }

        for (const auto& entry : fs::recursive_directory_iterator(root_path,
                fs::directory_options::skip_permission_denied)) {
            auto name = entry.path().filename().string();
            auto p = entry.path().string();

            bool should_remove = false;
            for (const auto& pattern : patterns) {
                if (pattern.starts_with("*")) {
                    auto ext = pattern.substr(1);
                    if (name.size() >= ext.size() &&
                        name.compare(name.size() - ext.size(), ext.size(), ext) == 0) {
                        should_remove = true;
                        break;
                    }
                } else if (name == pattern) {
                    should_remove = true;
                    break;
                } else if (p.find(pattern) != std::string::npos) {
                    should_remove = true;
                    break;
                }
            }

            if (should_remove) {
                try {
                    fs::remove_all(entry.path());
                    std::cout << "Removed: " << p << std::endl;
                    ++cleaned;
                } catch (const fs::filesystem_error& e) {
                    std::cerr << "Could not remove " << p << ": " << e.what() << std::endl;
                }
            }
        }
    }

    std::cout << "\nCleaned " << cleaned << " items." << std::endl;
    return 0;
}

} // namespace yv
