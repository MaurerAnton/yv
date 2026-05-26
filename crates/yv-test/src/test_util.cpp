#include "yv/test_util.hpp"
#include <fstream>
#include <cstdlib>
namespace yv::test_util {
std::filesystem::path temp_dir(){
    auto t = std::filesystem::temp_directory_path() / std::filesystem::path("yv-test-" + std::to_string(std::rand()));
    std::filesystem::create_directories(t); return t;
}
bool create_test_package(const std::filesystem::path& d, const std::string& n){
    std::filesystem::create_directories(d / "src" / n);
    std::ofstream(d / "pyproject.toml") << "[project]\nname=\"" << n << "\"\nversion=\"0.1.0\"\n";
    std::ofstream(d / "src" / n / "__init__.py") << "__version__=\"0.1.0\"\n"; return true;
}
}