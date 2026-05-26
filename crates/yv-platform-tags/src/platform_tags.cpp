#include "yv/platform_tags.hpp"
#include <sstream>

namespace yv {

std::vector<std::string> PlatformTags::current() {
    std::vector<std::string> tags;
#ifdef __linux__
    tags = manylinux_tags();
    tags.push_back("linux_x86_64");
    tags.push_back("manylinux1_x86_64");
    tags.push_back("manylinux2010_x86_64");
    tags.push_back("manylinux2014_x86_64");
    tags.push_back("manylinux_2_17_x86_64");
    tags.push_back("manylinux_2_24_x86_64");
    tags.push_back("manylinux_2_28_x86_64");
    tags.push_back("manylinux_2_31_x86_64");
    tags.push_back("manylinux_2_34_x86_64");
    tags.push_back("manylinux_2_35_x86_64");
#elif defined(__APPLE__)
    tags = macos_tags();
    tags.push_back("macosx_10_9_x86_64");
    tags.push_back("macosx_10_9_universal2");
    tags.push_back("macosx_11_0_arm64");
    tags.push_back("macosx_11_0_universal2");
#elif defined(_WIN32)
    tags = windows_tags();
    tags.push_back("win_amd64");
    tags.push_back("win32");
#endif
    tags.push_back("py3-none-any");
    tags.push_back("py2.py3-none-any");
    return tags;
}

bool PlatformTags::compatible(const std::string& filename, const std::vector<std::string>& tags) {
    for (auto& t : tags) {
        if (filename.find(t) != std::string::npos) return true;
    }
    return filename.find("-none-any") != std::string::npos;
}

std::vector<std::string> PlatformTags::from_filename(const std::string& filename) {
    std::vector<std::string> result;
    auto dot = filename.rfind(".whl");
    if (dot == std::string::npos) return result;
    auto base = filename.substr(0, dot);
    std::vector<std::string> parts;
    std::istringstream iss(base);
    std::string p;
    while (std::getline(iss, p, '-')) parts.push_back(p);
    if (parts.size() >= 3) {
        result.push_back(parts[parts.size()-3]);
        result.push_back(parts[parts.size()-2]);
        result.push_back(parts[parts.size()-1]);
    }
    return result;
}

std::string PlatformTags::python_tag() { return "py3"; }
std::string PlatformTags::abi_tag() { return "none"; }

std::vector<std::string> PlatformTags::manylinux_tags() {
    return {"manylinux_2_17_x86_64", "manylinux2014_x86_64", "manylinux1_x86_64"};
}
std::vector<std::string> PlatformTags::macos_tags() {
    return {"macosx_10_9_x86_64", "macosx_11_0_arm64"};
}
std::vector<std::string> PlatformTags::windows_tags() {
    return {"win_amd64", "win32"};
}
bool PlatformTags::is_universal(const std::string& tag) {
    return tag == "py3-none-any" || tag == "py2.py3-none-any";
}

} // namespace yv
