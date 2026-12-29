// Расширенный набор тестов для yv-build (обратная совместимость + проверка сборки)

#include "yv/build.hpp"

#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

using namespace yv::build;

namespace {

void write_text_file(const std::filesystem::path& path, const std::string& content) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    assert(ofs.good());
    ofs << content;
}

std::string read_text_file(const std::filesystem::path& path) {
    std::ifstream ifs(path, std::ios::binary);
    assert(ifs.good());
    return std::string((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
}

void test_build_empty_dir() {
    namespace fs = std::filesystem;
    auto tmp = fs::temp_directory_path() / "yv-test-build-empty";
    fs::remove_all(tmp);
    fs::create_directories(tmp);
    write_text_file(tmp / "pyproject.toml",
                    "[project]\nname = \"test-empty\"\nversion = \"0.1.0\"\n");

    auto out = tmp / "dist";
    auto r = build_wheel(tmp, out);
    // Минимальный проект без Python-исходников теперь успешно собирается в wheel через yv-build-backend
    assert(r.success);
    assert(fs::exists(r.wheel_path));
    assert(fs::path(r.wheel_path).filename().string() == "test_empty-0.1.0-py3-none-any.whl");

    fs::remove_all(tmp);
}

void test_build_result_default() {
    BuildResult r;
    assert(!r.success);
    assert(r.wheel_path.empty());
    assert(r.sdist_path.empty());
    assert(r.error.empty());
}

void test_build_wheel_and_sdist() {
    namespace fs = std::filesystem;
    auto tmp = fs::temp_directory_path() / "yv-test-build-full";
    fs::remove_all(tmp);
    fs::create_directories(tmp);

    write_text_file(tmp / "pyproject.toml",
                    "[project]\n"
                    "name = \"demo-pkg\"\n"
                    "version = \"1.2.3\"\n"
                    "description = \"Demo package\"\n"
                    "requires-python = \">=3.9\"\n"
                    "\n[tool.uv.build-backend]\n"
                    "module-name = \"demo_pkg\"\n");
    write_text_file(tmp / "src" / "demo_pkg" / "__init__.py", "__version__ = '1.2.3'\n");
    write_text_file(tmp / "src" / "demo_pkg" / "core.py", "def run():\n    return 42\n");
    write_text_file(tmp / "src" / "demo_pkg" / "__pycache__" / "junk.pyc", "junk");

    auto out = tmp / "dist";
    auto rw = build_wheel(tmp, out);
    assert(rw.success);
    assert(fs::exists(rw.wheel_path));

    auto rs = build_sdist(tmp, out);
    assert(rs.success);
    assert(fs::exists(rs.sdist_path));

    auto re = build_editable(tmp, out);
    assert(re.success);
    assert(fs::exists(re.wheel_path));

    auto rp = build_package(tmp, out);
    assert(rp.success);
    assert(fs::exists(rp.wheel_path));
    assert(fs::exists(rp.sdist_path));

    fs::remove_all(tmp);
}

void test_build_missing_pyproject() {
    namespace fs = std::filesystem;
    auto tmp = fs::temp_directory_path() / "yv-test-build-missing";
    fs::remove_all(tmp);
    fs::create_directories(tmp);

    auto r = build_wheel(tmp, tmp / "dist");
    assert(!r.success);
    assert(!r.error.empty());

    fs::remove_all(tmp);
}

} // namespace

int main() {
    std::cout << "=== Build Test Suite ===" << std::endl;
    test_build_empty_dir();
    test_build_result_default();
    test_build_wheel_and_sdist();
    test_build_missing_pyproject();
    std::cout << "=== ALL TESTS PASSED ===" << std::endl;
    return 0;
}
