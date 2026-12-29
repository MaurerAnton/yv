// Тесты для yv-build-backend: чистый C++20 PEP 517 / PEP 660 / PEP 427 / PEP 639

#include "yv/build_backend.hpp"
#include "yv/distribution_filename.hpp"
#include "yv/extract.hpp"

#include <cassert>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <variant>
#include <vector>

using namespace yv::build_backend;
namespace fs = std::filesystem;

namespace {

void write_file(const fs::path& path, const std::string& content) {
    fs::create_directories(path.parent_path());
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    assert(ofs.good());
    ofs << content;
}

fs::path make_temp_dir(const std::string& name) {
    auto dir = fs::temp_directory_path() / ("yv-test-backend-" + name);
    fs::remove_all(dir);
    fs::create_directories(dir);
    return dir;
}

// Создаёт типовой тестовый Python-проект в каталоге `root`
void create_sample_project(const fs::path& root) {
    write_file(root / "pyproject.toml",
        "[build-system]\n"
        "requires = [\"yv-build-backend==0.14.0\"]\n"
        "build-backend = \"yv_build_backend\"\n"
        "\n"
        "[project]\n"
        "name = \"sample-pkg\"\n"
        "version = \"2.1.0\"\n"
        "description = \"A sample package for testing\"\n"
        "readme = \"README.md\"\n"
        "requires-python = \">=3.10\"\n"
        "license = \"MIT OR Apache-2.0\"\n"
        "license-files = [\"LICENSE*\", \"NOTICE\"]\n"
        "keywords = [\"demo\", \"testing\"]\n"
        "classifiers = [\"Programming Language :: Python :: 3\"]\n"
        "dependencies = [\"requests>=2.0\", \"click>=8.0\"]\n"
        "\n"
        "[project.optional-dependencies]\n"
        "dev = [\"pytest>=7.0\"]\n"
        "\n"
        "[project.urls]\n"
        "Homepage = \"https://example.com/sample\"\n"
        "Repository = \"https://github.com/example/sample\"\n"
        "\n"
        "[project.scripts]\n"
        "sample-cli = \"sample_pkg.cli:main\"\n"
        "\n"
        "[project.gui-scripts]\n"
        "sample-gui = \"sample_pkg.gui:run\"\n"
        "\n"
        "[project.entry-points.\"sample.plugins\"]\n"
        "core = \"sample_pkg.plugins:core_plugin\"\n"
        "\n"
        "[tool.uv.build-backend]\n"
        "module-name = \"sample_pkg\"\n"
        "module-root = \"src\"\n"
        "source-exclude = [\"*.txt\"]\n"
        "wheel-exclude = [\"**/skip_me.py\"]\n"
        "\n"
        "[tool.uv.build-backend.data]\n"
        "scripts = \"bin_scripts\"\n"
    );

    write_file(root / "README.md", "# Sample Package\n\nHello from sample.\n");
    write_file(root / "LICENSE-MIT", "MIT License Text\n");
    write_file(root / "NOTICE", "Notice Text\n");

    write_file(root / "src" / "sample_pkg" / "__init__.py", "__version__ = \"2.1.0\"\n");
    write_file(root / "src" / "sample_pkg" / "cli.py", "def main():\n    print('hi')\n");
    write_file(root / "src" / "sample_pkg" / "gui.py", "def run():\n    pass\n");
    write_file(root / "src" / "sample_pkg" / "plugins.py", "core_plugin = {}\n");
    write_file(root / "src" / "sample_pkg" / "skip_me.py", "SHOULD_NOT_BE_IN_WHEEL = True\n");
    write_file(root / "src" / "sample_pkg" / "notes.txt", "excluded source txt\n");
    write_file(root / "src" / "sample_pkg" / "__pycache__" / "cli.cpython-312.pyc", "bytecode");
    write_file(root / "bin_scripts" / "run.sh", "#!/bin/sh\necho hi\n");
}

void test_settings_parsing() {
    auto settings = BuildBackendSettings::from_pyproject_toml(
        "[tool.uv.build-backend]\n"
        "module-name = \"my_mod\"\n"
        "module-root = \"lib\"\n"
        "default-excludes = false\n"
        "namespace = false\n"
        "source-include = [\"src/**/*.py\"]\n"
        "source-exclude = [\"*.tmp\"]\n"
        "wheel-exclude = [\"secret.py\"]\n"
        "[tool.uv.build-backend.data]\n"
        "purelib = \"p\"\n"
        "platlib = \"pl\"\n"
        "headers = \"h\"\n"
        "scripts = \"s\"\n"
        "data = \"d\"\n"
    );
    assert(settings.module_name == "my_mod");
    assert(settings.module_root == "lib");
    assert(!settings.default_excludes);
    assert(!settings.namespace_pkg);
    assert(settings.source_include.size() == 1);
    assert(settings.source_exclude.size() == 1);
    assert(settings.wheel_exclude.size() == 1);
    assert(settings.data_dirs.size() == 5);
    assert(settings.data_dirs.at(DataScheme::Scripts) == "s");
    assert(settings.data_dirs.at(DataScheme::Headers) == "h");

    // [tool.yv.build-backend] имеет приоритет поверх [tool.uv.build-backend]
    auto merged = BuildBackendSettings::from_pyproject_toml(
        "[tool.uv.build-backend]\n"
        "module-name = \"from_uv\"\n"
        "module-root = \"src\"\n"
        "[tool.yv.build-backend]\n"
        "module-name = \"from_yv\"\n"
    );
    assert(merged.module_name == "from_yv");
    assert(merged.module_root == "src");
    std::cout << "  PASS: test_settings_parsing" << std::endl;
}

void test_metadata_and_entry_points() {
    auto tmp = make_temp_dir("metadata");
    create_sample_project(tmp);

    auto meta = PyProjectMetadata::from_source_tree(tmp);
    meta.validate();

    assert(meta.name.as_str() == "sample-pkg");
    assert(meta.version.to_string() == "2.1.0");
    assert(meta.summary == "A sample package for testing");
    assert(meta.readme.has_value());
    assert(meta.readme->content_type == "text/markdown");
    assert(meta.readme->description_content_type_header() == "text/markdown");
    assert(meta.license.spdx_expression == "MIT OR Apache-2.0");
    assert(meta.license_files.size() == 2);

    auto core = meta.to_core_metadata_string();
    assert(core.find("Metadata-Version: 2.4\n") != std::string::npos);
    assert(core.find("Name: sample-pkg\n") != std::string::npos);
    assert(core.find("Version: 2.1.0\n") != std::string::npos);
    assert(core.find("Summary: A sample package for testing\n") != std::string::npos);
    assert(core.find("License-Expression: MIT OR Apache-2.0\n") != std::string::npos);
    assert(core.find("License-File: LICENSE-MIT\n") != std::string::npos);
    assert(core.find("License-File: NOTICE\n") != std::string::npos);
    assert(core.find("Requires-Dist: requests>=2.0\n") != std::string::npos);
    assert(core.find("Provides-Extra: dev\n") != std::string::npos);
    assert(core.find("Requires-Dist: pytest>=7.0; extra == \"dev\"\n") != std::string::npos);
    assert(core.find("Description-Content-Type: text/markdown\n") != std::string::npos);
    assert(core.find("# Sample Package") != std::string::npos);

    auto ep = meta.to_entry_points_txt();
    assert(ep.find("[console_scripts]\n") != std::string::npos);
    assert(ep.find("sample-cli = sample_pkg.cli:main\n") != std::string::npos);
    assert(ep.find("[gui_scripts]\n") != std::string::npos);
    assert(ep.find("sample-gui = sample_pkg.gui:run\n") != std::string::npos);
    assert(ep.find("[sample.plugins]\n") != std::string::npos);
    assert(ep.find("core = sample_pkg.plugins:core_plugin\n") != std::string::npos);

    auto wheel_txt = meta.to_wheel_file_string("py3-none-any", "yv-build-backend");
    assert(wheel_txt.find("Wheel-Version: 1.0\n") != std::string::npos);
    assert(wheel_txt.find("Generator: yv-build-backend\n") != std::string::npos);
    assert(wheel_txt.find("Root-Is-Purelib: true\n") != std::string::npos);
    assert(wheel_txt.find("Tag: py3-none-any\n") != std::string::npos);

    fs::remove_all(tmp);
    std::cout << "  PASS: test_metadata_and_entry_points" << std::endl;
}

void test_build_wheel_and_verify() {
    auto tmp = make_temp_dir("wheel");
    auto project = tmp / "project";
    auto dist = tmp / "dist";
    create_sample_project(project);

    auto settings = BuildBackendSettings::from_source_tree(project);
    auto wheel_name = build_wheel(project, dist, settings);
    assert(wheel_name == "sample_pkg-2.1.0-py3-none-any.whl");
    auto wheel_path = dist / wheel_name;
    assert(fs::is_regular_file(wheel_path));

    // Проверяем разбор имени через yv::dist::WheelFilename
    auto parsed = yv::filename::WheelFilename::parse(wheel_name);
    assert(std::holds_alternative<yv::filename::WheelFilename>(parsed));

    // Извлекаем wheel стандартным yv::extract
    auto extract_dir = tmp / "extracted";
    auto res = yv::extract::extract_zip(wheel_path, extract_dir);
    assert(!res.extracted_files.empty());

    assert(fs::is_regular_file(extract_dir / "sample_pkg" / "__init__.py"));
    assert(fs::is_regular_file(extract_dir / "sample_pkg" / "cli.py"));
    assert(fs::is_regular_file(extract_dir / "sample_pkg" / "plugins.py"));
    assert(!fs::exists(extract_dir / "sample_pkg" / "skip_me.py"));
    assert(!fs::exists(extract_dir / "sample_pkg" / "notes.txt"));
    assert(!fs::exists(extract_dir / "sample_pkg" / "__pycache__"));
    assert(fs::is_regular_file(extract_dir / "sample_pkg-2.1.0.data" / "scripts" / "run.sh"));

    // Проверяем METADATA, WHEEL, entry_points.txt, RECORD и SHA-256
    auto metadata_opt = yv::extract::read_file_from_archive(wheel_path, "sample_pkg-2.1.0.dist-info/METADATA");
    auto wheel_opt = yv::extract::read_file_from_archive(wheel_path, "sample_pkg-2.1.0.dist-info/WHEEL");
    auto ep_opt = yv::extract::read_file_from_archive(wheel_path, "sample_pkg-2.1.0.dist-info/entry_points.txt");
    auto record_opt = yv::extract::read_file_from_archive(wheel_path, "sample_pkg-2.1.0.dist-info/RECORD");
    auto init_opt = yv::extract::read_file_from_archive(wheel_path, "sample_pkg/__init__.py");
    assert(metadata_opt && wheel_opt && ep_opt && record_opt && init_opt);

    assert(metadata_opt->find("Name: sample-pkg") != std::string::npos);
    assert(wheel_opt->find("Tag: py3-none-any") != std::string::npos);
    assert(ep_opt->find("sample-cli = sample_pkg.cli:main") != std::string::npos);

    // Сверяем SHA-256 в RECORD с фактическим содержимым `sample_pkg/__init__.py`
    std::string expected_hash = "sha256=" + sha256_base64url_nopad(*init_opt);
    assert(record_opt->find("sample_pkg/__init__.py," + expected_hash + ",") != std::string::npos);
    assert(record_opt->find("sample_pkg-2.1.0.dist-info/RECORD,,\n") != std::string::npos);

    // Проверяем наличие лицензий в .dist-info/licenses/
    assert(fs::is_regular_file(extract_dir / "sample_pkg-2.1.0.dist-info" / "licenses" / "LICENSE-MIT"));
    assert(fs::is_regular_file(extract_dir / "sample_pkg-2.1.0.dist-info" / "licenses" / "NOTICE"));

    fs::remove_all(tmp);
    std::cout << "  PASS: test_build_wheel_and_verify" << std::endl;
}

void test_build_editable_with_mtime() {
    auto tmp = make_temp_dir("editable");
    auto project = tmp / "project";
    auto dist = tmp / "dist";
    create_sample_project(project);

    auto settings = BuildBackendSettings::from_source_tree(project);
    auto wheel_name = build_editable(project, dist, settings);
    assert(wheel_name == "sample_pkg-2.1.0-py3-none-any.whl");

    auto wheel_path = dist / wheel_name;
    auto pth_opt = yv::extract::read_file_from_archive(wheel_path, "sample_pkg.pth");
    assert(pth_opt.has_value());
    auto abs_root = fs::absolute(project / "src").lexically_normal().generic_string();
    assert(pth_opt->find(abs_root) != std::string::npos);
    assert(!yv::extract::read_file_from_archive(wheel_path, "sample_pkg/__init__.py").has_value());
    assert(yv::extract::read_file_from_archive(wheel_path, "sample_pkg-2.1.0.dist-info/METADATA").has_value());

    // Проверяем prepare_metadata_for_build_wheel
    auto meta_out = tmp / "meta";
    auto di_name = prepare_metadata_for_build_wheel(project, meta_out, settings);
    assert(di_name == "sample_pkg-2.1.0.dist-info");
    assert(fs::is_regular_file(meta_out / di_name / "METADATA"));
    assert(fs::is_regular_file(meta_out / di_name / "WHEEL"));
    assert(fs::is_regular_file(meta_out / di_name / "entry_points.txt"));

    // Проверяем детерминизм при фиксированном SOURCE_DATE_EPOCH
    auto dist1 = tmp / "d1";
    auto dist2 = tmp / "d2";
    auto w1 = dist1 / build_wheel(project, dist1, settings);
    auto w2 = dist2 / build_wheel(project, dist2, settings);
    std::ifstream f1(w1, std::ios::binary), f2(w2, std::ios::binary);
    std::string s1((std::istreambuf_iterator<char>(f1)), {});
    std::string s2((std::istreambuf_iterator<char>(f2)), {});
    assert(!s1.empty() && s1 == s2);

    fs::remove_all(tmp);
    std::cout << "  PASS: test_build_editable_with_mtime" << std::endl;
}

void test_build_sdist_and_verify() {
    auto tmp = make_temp_dir("sdist");
    auto project = tmp / "project";
    auto dist = tmp / "dist";
    create_sample_project(project);

    auto settings = BuildBackendSettings::from_source_tree(project);
    auto sdist_name = build_sdist(project, dist, settings);
    assert(sdist_name == "sample_pkg-2.1.0.tar.gz");
    auto sdist_path = dist / sdist_name;
    assert(fs::is_regular_file(sdist_path));

    auto extract_dir = tmp / "sdist-extracted";
    auto res = yv::extract::extract_tar(sdist_path, extract_dir);
    assert(!res.extracted_files.empty());

    auto top = extract_dir / "sample_pkg-2.1.0";
    assert(fs::is_regular_file(top / "pyproject.toml"));
    assert(fs::is_regular_file(top / "PKG-INFO"));
    assert(fs::is_regular_file(top / "README.md"));
    assert(fs::is_regular_file(top / "LICENSE-MIT"));
    assert(fs::is_regular_file(top / "NOTICE"));
    assert(fs::is_regular_file(top / "src" / "sample_pkg" / "__init__.py"));
    assert(!fs::exists(top / "src" / "sample_pkg" / "notes.txt"));
    assert(!fs::exists(top / "src" / "sample_pkg" / "__pycache__"));

    auto pkg_info = yv::extract::read_file_from_archive(
        sdist_path, "sample_pkg-2.1.0/PKG-INFO");
    assert(pkg_info.has_value());
    assert(pkg_info->find("Metadata-Version: 2.4") != std::string::npos);
    assert(pkg_info->find("Name: sample-pkg") != std::string::npos);

    fs::remove_all(tmp);
    std::cout << "  PASS: test_build_sdist_and_verify" << std::endl;
}

} // namespace

int main() {
    std::cout << "=== Build Backend Test Suite ===" << std::endl;
    test_settings_parsing();
    test_metadata_and_entry_points();
    test_build_wheel_and_verify();
    test_build_editable_with_mtime();
    test_build_sdist_and_verify();
    std::cout << "=== ALL TESTS PASSED ===" << std::endl;
    return 0;
}
