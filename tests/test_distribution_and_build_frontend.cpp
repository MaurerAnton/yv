// Тесты для yv-distribution (DistributionDatabase, BuiltWheelIndex, SourceDistBuilder)
// и yv-build-frontend (SourceBuild, BuildBackendConfig) с MockPyPIServer и WheelBuilder.

#include "yv/build_frontend.hpp"
#include "yv/distribution.hpp"
#include "yv/client.hpp"
#include "yv/wheel_builder.hpp"
#include "yv/mock_pypi.hpp"
#include "yv/extract.hpp"

#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <variant>
#include <vector>

namespace fs = std::filesystem;
using namespace yv::dist;
using namespace yv::build_frontend;
using namespace yv::test_util;

namespace {

void write_text(const fs::path& p, const std::string& content) {
    fs::create_directories(p.parent_path());
    std::ofstream ofs(p, std::ios::binary | std::ios::trunc);
    assert(ofs.good());
    ofs << content;
}

fs::path make_temp_dir(const std::string& name) {
    fs::path dir = fs::temp_directory_path() / ("yv-test-distbf-" + name);
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    return dir;
}

// ============================================================
// 1. BuildBackendConfig: кастомный и дефолтный setuptools бэкенды
// ============================================================

void test_build_backend_config() {
    // 1a. Кастомный бэкенд с requires и backend-path
    const std::string custom_toml =
        "[build-system]\n"
        "requires = [\"hatchling>=1.0\", \"wheel\"]\n"
        "build-backend = \"hatchling.build\"\n"
        "backend-path = [\"_build\"]\n";
    auto res = BuildBackendConfig::from_pyproject_toml(custom_toml);
    assert(std::holds_alternative<BuildBackendConfig>(res));
    const auto& cfg = std::get<BuildBackendConfig>(res);
    assert(cfg.explicit_section);
    assert(cfg.build_backend == "hatchling.build");
    assert(cfg.backend_module() == "hatchling.build");
    assert(cfg.backend_object().empty());
    assert(cfg.requires_raw.size() == 2);
    assert(cfg.requires_.size() == 2);
    assert(cfg.requires_[0].name == "hatchling");
    assert(cfg.backend_path.has_value() && *cfg.backend_path == "_build");
    assert(!cfg.is_native_backend());

    // 1b. Отсутствует pyproject.toml -> legacy setuptools
    const fs::path empty_dir = make_temp_dir("legacy");
    auto legacy = BuildBackendConfig::from_source_dir(empty_dir);
    assert(std::holds_alternative<BuildBackendConfig>(legacy));
    const auto& lcfg = std::get<BuildBackendConfig>(legacy);
    assert(!lcfg.has_pyproject_toml);
    assert(!lcfg.explicit_section);
    assert(lcfg.build_backend == "setuptools.build_meta:__legacy__");
    assert(lcfg.backend_module() == "setuptools.build_meta");
    assert(lcfg.backend_object() == "__legacy__");

    // 1c. pyproject.toml без секции [build-system] -> legacy default
    const fs::path no_bs_dir = make_temp_dir("no-bs");
    write_text(no_bs_dir / "pyproject.toml", "[project]\nname = \"demo\"\nversion = \"1.0\"\n");
    auto no_bs = BuildBackendConfig::from_source_dir(no_bs_dir);
    assert(std::holds_alternative<BuildBackendConfig>(no_bs));
    const auto& ncfg = std::get<BuildBackendConfig>(no_bs);
    assert(ncfg.has_pyproject_toml);
    assert(!ncfg.explicit_section);
    assert(ncfg.build_backend == "setuptools.build_meta:__legacy__");

    // 1d. Нативный бэкенд
    const std::string native_toml =
        "[build-system]\n"
        "requires = [\"uv_build>=0.8\"]\n"
        "build-backend = \"uv_build\"\n";
    auto native = BuildBackendConfig::from_pyproject_toml(native_toml);
    assert(std::holds_alternative<BuildBackendConfig>(native));
    assert(std::get<BuildBackendConfig>(native).is_native_backend());

    std::cout << "  PASS: BuildBackendConfig" << std::endl;
}

// ============================================================
// 2. DistributionDatabase против MockPyPIServer (sidecar + полный .whl)
// ============================================================

Dist make_registry_dist(const RegistryBuiltWheel& wheel, const IndexUrl& index) {
    RegistryBuiltDist rdist;
    rdist.wheels.push_back(wheel);
    rdist.best_wheel_index = 0;
    return Dist(BuiltDist::registry(rdist.wheels, std::nullopt));
}

void test_distribution_database_mock_pypi() {
    MockPyPIServer server;
    server.add_package("demo-pkg", "A demo package");

    WheelBuilder wb("demo-pkg", "1.2.3");
    wb.set_summary("Demo package for yv tests");
    wb.set_requires_python(">=3.10");
    wb.add_requires_dist("requests>=2.0");
    wb.add_package("demo_pkg", "VALUE = 42\n");
    const std::vector<std::uint8_t> wheel_bytes = wb.build();

    // Регистрируем wheel с sidecar-метаданными
    server.add_wheel(wb, ">=3.10");
    // Также регистрируем wheel БЕЗ sidecar для проверки полной загрузки .whl
    WheelBuilder wb2("no-sidecar", "0.5.0");
    wb2.add_requires_dist("click>=8.0");
    wb2.add_package("no_sidecar", "X = 1\n");
    server.add_wheel("no-sidecar", "0.5.0", wb2.build(), ">=3.9", false, std::nullopt);

    const fs::path cache_root = make_temp_dir("cache");
    yv::cache::Cache cache(cache_root);
    IndexLocations locs(Index(IndexUrl::parse(server.url() + "/simple/"), false, false, false),
                        {}, {}, false);
    yv::client::RegistryClient client(yv::client::BaseClient{}, yv::cache::Cache(cache_root), locs);
    DistributionDatabase db(client, cache);

    // --- 2a. fetch_package_versions ---
    auto files = db.fetch_package_versions(yv::PackageName("demo-pkg"), locs);
    assert(files.size() >= 1);
    const File* demo_file = nullptr;
    for (const auto& f : files) {
        if (f.filename().ends_with(".whl")) demo_file = &f;
    }
    assert(demo_file != nullptr);
    assert(demo_file->filename() == wb.wheel_filename());

    // --- 2b. get_or_build_wheel_metadata (быстрый путь .metadata sidecar!) ---
    RegistryBuiltWheel rwheel;
    rwheel.filename = demo_file->filename();
    rwheel.file = std::make_shared<File>(*demo_file);
    rwheel.index = IndexUrl::parse(server.url() + "/simple/");
    auto parsed_wf = yv::filename::WheelFilename::parse(rwheel.filename);
    assert(std::holds_alternative<yv::filename::WheelFilename>(parsed_wf));
    rwheel.parsed_filename = std::get<yv::filename::WheelFilename>(parsed_wf);

    Dist dist_with_sidecar = make_registry_dist(rwheel, rwheel.index);
    auto meta_var = db.get_or_build_wheel_metadata(dist_with_sidecar, "demo-pkg");
    assert(std::holds_alternative<WheelMetadata>(meta_var));
    const auto& wm = std::get<WheelMetadata>(meta_var);
    assert(wm.core.name == "demo-pkg");
    assert(wm.core.version == "1.2.3");
    assert(wm.source_kind == "sidecar");
    assert(wm.core.requires_dist.size() == 1);
    assert(wm.core.requires_dist[0].find("requests") != std::string::npos);

    // --- 2c. get_or_build_wheel (полное скачивание .whl + SHA-256 + распаковка) ---
    auto wheel_var = db.get_or_build_wheel(dist_with_sidecar, "demo-pkg", HashPolicy::Validate);
    assert(std::holds_alternative<LocalWheel>(wheel_var));
    const auto& lw = std::get<LocalWheel>(wheel_var);
    assert(lw.filename == wb.wheel_filename());
    assert(fs::is_directory(lw.target));
    assert(fs::exists(lw.target / "demo_pkg" / "__init__.py"));
    assert(!lw.from_cache);
    assert(lw.hashes.sha256.has_value());

    // Повторный вызов должен вернуться из кэша (from_cache == true)
    db.clear_memory_cache();
    auto wheel_cached_var = db.get_or_build_wheel(dist_with_sidecar, "demo-pkg", HashPolicy::Validate);
    assert(std::holds_alternative<LocalWheel>(wheel_cached_var));
    assert(std::get<LocalWheel>(wheel_cached_var).from_cache);

    // --- 2d. Wheel без sidecar -> полное скачивание + извлечение METADATA ---
    Dist dist_no_sidecar = make_registry_dist(rwheel, rwheel.index);
    {
        RegistryBuiltWheel rw2;
        rw2.filename = wb2.wheel_filename();
        rw2.file = std::make_shared<File>(wb2.wheel_filename(),
                                          yv::dist::FileLocation::absolute(
                                              server.file_url(wb2.wheel_filename())),
                                          yv::pypi::Hashes{});
        rw2.index = IndexUrl::parse(server.url() + "/simple/");
        auto pwf2 = yv::filename::WheelFilename::parse(rw2.filename);
        assert(std::holds_alternative<yv::filename::WheelFilename>(pwf2));
        rw2.parsed_filename = std::get<yv::filename::WheelFilename>(pwf2);
        dist_no_sidecar = make_registry_dist(rw2, rw2.index);
    }
    auto meta2_var = db.get_or_build_wheel_metadata(dist_no_sidecar, "no-sidecar");
    assert(std::holds_alternative<WheelMetadata>(meta2_var));
    const auto& wm2 = std::get<WheelMetadata>(meta2_var);
    assert(wm2.core.name == "no-sidecar");
    assert(wm2.core.version == "0.5.0");
    assert(wm2.core.requires_dist.size() == 1);
    assert(wm2.core.requires_dist[0].find("click") != std::string::npos);

    // --- 2e. Батчевая сборка wheel в потоках ---
    auto batch = db.get_or_build_wheels_batch(
        {{dist_with_sidecar, "demo-pkg"}, {dist_no_sidecar, "no-sidecar"}},
        HashPolicy::None, 2);
    assert(batch.size() == 2);
    assert(std::holds_alternative<LocalWheel>(batch[0].second));
    assert(std::holds_alternative<LocalWheel>(batch[1].second));

    // --- 2f. Проверка отбраковки битого SHA-256 ---
    yv::pypi::Hashes bad_hashes;
    bad_hashes.sha256 = yv::SmallString(std::string(64, '0'));
    auto err = BuiltWheelIndex::verify_hashes(fs::path(lw.wheel_file.value_or(wb.write_to(cache_root / "tmp.whl"))),
                                              bad_hashes, HashPolicy::Validate);
    assert(err.has_value() && err->kind() == DistErrorKind::HashMismatch);

    std::cout << "  PASS: DistributionDatabase against MockPyPIServer" << std::endl;
}

// ============================================================
// 3. SourceBuild: нативный C++ быстрый путь uv_build / yv_build
// ============================================================

void create_native_project(const fs::path& root, const std::string& backend_name) {
    write_text(root / "pyproject.toml",
        "[build-system]\n"
        "requires = []\n"
        "build-backend = \"" + backend_name + "\"\n"
        "\n"
        "[project]\n"
        "name = \"native-demo\"\n"
        "version = \"0.9.1\"\n"
        "description = \"Native C++ build backend test\"\n"
        "requires-python = \">=3.9\"\n"
        "dependencies = [\"attrs>=21.0\"]\n");
    write_text(root / "src" / "native_demo" / "__init__.py", "__version__ = '0.9.1'\n");
}

void test_source_build_native_fast_path() {
    const fs::path proj = make_temp_dir("native-proj");
    const fs::path out = make_temp_dir("native-out");
    create_native_project(proj, "uv_build");

    SourceBuild sb;
    BuildFrontendOptions opts;
    opts.no_build_isolation = true;  // нативный бэкенд не должен даже требовать Python
    auto setup_res = sb.setup(proj, opts);
    assert(std::holds_alternative<std::monostate>(setup_res));
    assert(sb.is_setup());
    assert(sb.is_native_backend());
    assert(SourceBuild::is_native_backend_name("uv_build"));
    assert(SourceBuild::is_native_backend_name("yv_build"));
    assert(SourceBuild::is_native_backend_name("yv_build_backend"));
    assert(!SourceBuild::is_native_backend_name("setuptools.build_meta:__legacy__"));

    // Динамические requires для нативного бэкенда всегда пусты
    auto dyn_reqs = sb.get_requires_for_build_wheel();
    assert(std::holds_alternative<std::vector<yv::Requirement>>(dyn_reqs));
    assert(std::get<std::vector<yv::Requirement>>(dyn_reqs).empty());

    // prepare_metadata_for_build_wheel
    const fs::path meta_dir = out / "meta";
    auto meta_res = sb.prepare_metadata_for_build_wheel(meta_dir);
    assert(std::holds_alternative<BuildArtifact>(meta_res));
    const auto& meta_art = std::get<BuildArtifact>(meta_res);
    assert(meta_art.native_fast_path);
    assert(meta_art.filename == "native_demo-0.9.1.dist-info");
    assert(fs::exists(meta_art.path / "METADATA"));

    // build_wheel
    const fs::path whl_dir = out / "wheels";
    auto whl_res = sb.build_wheel(whl_dir);
    assert(std::holds_alternative<BuildArtifact>(whl_res));
    const auto& whl_art = std::get<BuildArtifact>(whl_res);
    assert(whl_art.native_fast_path);
    assert(whl_art.filename == "native_demo-0.9.1-py3-none-any.whl");
    assert(fs::exists(whl_art.path));

    // Проверяем валидность полученного wheel через yv::metadata
    auto core_var = yv::metadata::read_wheel_metadata(whl_art.path);
    assert(std::holds_alternative<yv::pypi::CoreMetadata>(core_var));
    assert(std::get<yv::pypi::CoreMetadata>(core_var).version == "0.9.1");

    // build_sdist
    const fs::path sdist_dir = out / "sdists";
    auto sdist_res = sb.build_sdist(sdist_dir);
    assert(std::holds_alternative<BuildArtifact>(sdist_res));
    const auto& sdist_art = std::get<BuildArtifact>(sdist_res);
    assert(sdist_art.native_fast_path);
    assert(sdist_art.filename == "native_demo-0.9.1.tar.gz");
    assert(fs::exists(sdist_art.path));

    // build_editable (PEP 660)
    const fs::path edit_dir = out / "editable";
    auto edit_res = sb.build_editable(edit_dir);
    assert(std::holds_alternative<BuildArtifact>(edit_res));
    const auto& edit_art = std::get<BuildArtifact>(edit_res);
    assert(edit_art.native_fast_path);
    assert(edit_art.filename.find(".whl") != std::string::npos);
    assert(fs::exists(edit_art.path));

    // Проверяем, что внутри editable wheel есть .pth файл
    auto entries = yv::extract::list_entries(edit_art.path);
    bool has_pth = false;
    for (const auto& e : entries) {
        if (e.path.ends_with(".pth")) has_pth = true;
    }
    assert(has_pth);

    // Проверяем также бэкенд yv_build и публичную статику PEP 517 раннера
    const fs::path proj2 = make_temp_dir("native-proj-yv");
    create_native_project(proj2, "yv_build");
    SourceBuild sb2;
    assert(std::holds_alternative<std::monostate>(sb2.setup(proj2, opts)));
    auto whl2 = sb2.build_wheel(out / "wheels2");
    assert(std::holds_alternative<BuildArtifact>(whl2));
    assert(std::holds_alternative<BuildArtifact>(sb2.build_sdist(out / "sdists2")));

    std::string runner = SourceBuild::build_pep517_runner_script();
    assert(runner.find("__YV_PEP517_RESULT__") != std::string::npos);
    assert(runner.find("build_wheel") != std::string::npos);
    assert(runner.find("build_sdist") != std::string::npos);
    assert(runner.find("build_editable") != std::string::npos);

    std::cout << "  PASS: SourceBuild native C++ fast-path" << std::endl;
}

} // namespace

int main() {
    std::cout << "Running distribution & build_frontend tests..." << std::endl;
    test_build_backend_config();
    test_distribution_database_mock_pypi();
    test_source_build_native_fast_path();
    std::cout << "All distribution & build_frontend tests passed!" << std::endl;
    return 0;
}
