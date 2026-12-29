// Модульные тесты для крейта yv-lock: разбор uv.lock v1, round-trip, Resolution,
// satisfies, preferences, экспорт (requirements.txt / pylock.toml / CycloneDX) и дерево зависимостей.

#include "yv/lock.hpp"

#include <toml.hpp>
#include <nlohmann/json.hpp>

#include <cassert>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

using namespace yv::lock;

namespace {

// Много-пакетный документ uv.lock v1 в реальном формате upstream uv.
const char* kSampleUvLock = R"(
version = 1
revision = 3
requires-python = ">=3.10"
resolution-markers = ["sys_platform == 'win32'", "sys_platform != 'win32'"]
[options]
exclude-newer = "2024-01-01T00:00:00Z"
fork-strategy = "fewest"
prerelease = "if-necessary"
resolution-mode = "highest"
[manifest]
members = ["my-app"]
exclude-newer = "2024-01-01T00:00:00Z"
requirements = ["ruff>=0.4.0"]
[manifest.dependency-groups]
dev = ["pytest>=8.0"]
[[package]]
name = "my-app"
version = "0.1.0"
source = { virtual = "." }
dependencies = [{ name = "requests" }, { name = "pywin32", marker = "sys_platform == 'win32'" }]
[package.optional-dependencies]
http = [{ name = "httpx" }]
speed = [{ name = "orjson" }]
[package.dev-dependencies]
dev = [{ name = "pytest" }]
[package.metadata]
requires-dist = [{ name = "requests" }, { name = "httpx", marker = "extra == 'http'" }]
provides-extras = ["http", "speed"]
[[package]]
name = "requests"
version = "2.31.0"
source = { registry = "https://pypi.org/simple" }
dependencies = [{ name = "urllib3" }]
sdist = { url = "https://files.pythonhosted.org/packages/requests-2.31.0.tar.gz", hash = "sha256:aaaa1111", size = 100000, upload-time = "2024-01-01T00:00:00Z" }
[[package]]
name = "urllib3"
version = "2.2.0"
source = { registry = "https://pypi.org/simple" }
wheels = [{ url = "https://files.pythonhosted.org/packages/urllib3-2.2.0-py3-none-any.whl", hash = "sha256:bbbb2222", size = 120000, upload-time = "2024-01-02T00:00:00Z" }]
sdist = { url = "https://files.pythonhosted.org/packages/urllib3-2.2.0.tar.gz", hash = "sha256:cccc3333", size = 110000 }
[[package]]
name = "pywin32"
version = "306"
source = { registry = "https://pypi.org/simple" }
resolution-markers = ["sys_platform == 'win32'"]
dependencies = []
[[package]]
name = "pytest"
version = "8.1.1"
source = { registry = "https://pypi.org/simple" }
[[package]]
name = "httpx"
version = "0.27.0"
source = { registry = "https://pypi.org/simple" }
[[package]]
name = "orjson"
version = "3.10.0"
source = { registry = "https://pypi.org/simple" }
[[package]]
name = "local-lib"
version = "1.0.0"
source = { editable = "packages/local-lib" }
[[package]]
name = "gitdep"
version = "0.2.0"
source = { git = "https://github.com/example/gitdep?rev=abc#0123456789abcdef0123456789abcdef01234567", subdirectory = "py" }
)";

yv::MarkerEnvironment make_env(const char* os, const char* machine, const char* sys, const char* plat) {
    yv::MarkerEnvironmentBuilder b;
    b.implementation_name = "cpython"; b.implementation_version = "3.12.1";
    b.os_name = os; b.platform_machine = machine;
    b.platform_python_implementation = "CPython"; b.platform_release = "6.8.0";
    b.platform_system = "Linux"; b.platform_version = "#1 SMP";
    b.python_full_version = "3.12.1"; b.python_version = "3.12"; b.sys_platform = sys;
    auto env = *b.build();
    if (std::string(sys) == "win32") env.platform_system = plat;
    return env;
}
yv::MarkerEnvironment make_linux_env() { return make_env("posix", "x86_64", "linux", "Linux"); }
yv::MarkerEnvironment make_windows_env() { return make_env("nt", "AMD64", "win32", "Windows"); }

void test_parse_real_uv_lock() {
    Lock lock = Lock_from_toml(kSampleUvLock);
    assert(lock.version == LOCK_VERSION);
    assert(lock.revision == LOCK_REVISION);
    assert(lock.requires_python == ">=3.10");
    assert(lock.resolution_markers.size() == 2);
    assert(lock.options.fork_strategy == "fewest");
    assert(lock.options.resolution_mode == "highest");
    assert(lock.manifest.members.size() == 1 && lock.manifest.members[0] == "my-app");
    assert(lock.packages.size() == 9);

    const Package* app = lock.find_package("my-app");
    assert(app != nullptr);
    assert(app->source.is_virtual() && app->source.value == ".");
    assert(app->dependencies.size() == 2);
    assert(app->optional_dependencies.count("http") == 1);
    assert(app->optional_dependencies.count("speed") == 1);
    assert(app->dev_dependencies.count("dev") == 1);
    assert(app->metadata.has_value());
    assert(app->metadata->provides_extras.size() == 2);

    const Package* req = lock.find_package("requests");
    assert(req != nullptr && req->sdist.has_value());
    assert(req->sdist->filename() == "requests-2.31.0.tar.gz");
    assert(req->sdist->size == 100000);

    const Package* urllib3 = lock.find_package("urllib3");
    assert(urllib3 != nullptr && urllib3->wheels.size() == 1);
    assert(urllib3->wheels[0].filename() == "urllib3-2.2.0-py3-none-any.whl");
    assert(urllib3->wheels[0].parsed_filename().has_value());

    const Package* pywin = lock.find_package("pywin32");
    assert(pywin != nullptr && pywin->resolution_markers.size() == 1);

    const Package* editable = lock.find_package("local-lib");
    assert(editable != nullptr && editable->source.is_editable());
    assert(editable->source.value == "packages/local-lib");

    const Package* gitdep = lock.find_package("gitdep");
    assert(gitdep != nullptr && gitdep->source.is_git());
    assert(gitdep->source.subdirectory == "py");
    std::cout << "[PASS] test_parse_real_uv_lock\n";
}

void test_toml_round_trip() {
    Lock original = Lock_from_toml(kSampleUvLock);
    std::string serialized = Lock_to_toml(original);
    assert(serialized.find("version = 1") != std::string::npos);
    assert(serialized.find("source = { virtual = \".\" }") != std::string::npos);
    assert(serialized.find("source = { editable = \"packages/local-lib\" }") != std::string::npos);

    Lock reparsed = Lock_from_toml(serialized);
    assert(reparsed.version == original.version);
    assert(reparsed.revision == original.revision);
    assert(reparsed.requires_python == original.requires_python);
    assert(reparsed.resolution_markers == original.resolution_markers);
    assert(reparsed.options == original.options);
    assert(reparsed.manifest.members == original.manifest.members);
    assert(reparsed.manifest.requirements == original.manifest.requirements);
    assert(reparsed.manifest.dependency_groups == original.manifest.dependency_groups);
    assert(reparsed.packages.size() == original.packages.size());
    for (const auto& orig_pkg : original.packages) {
        const Package* p = reparsed.find_package(orig_pkg.name, orig_pkg.version);
        assert(p != nullptr);
        assert(*p == orig_pkg);
    }
    // Повторная сериализация должна быть байт-в-байт идентична.
    assert(Lock_to_toml(reparsed) == serialized);
    std::cout << "[PASS] test_toml_round_trip\n";
}

void test_to_resolution_platform_and_extras() {
    Lock lock = Lock_from_toml(kSampleUvLock);
    auto linux_env = make_linux_env();
    auto win_env = make_windows_env();

    // Linux без extras/groups: requests -> urllib3, без pywin32
    auto res_linux = lock.to_resolution(linux_env, {}, {}, {"my-app"});
    assert(res_linux.contains(yv::dist::PackageId("my-app", "0.1.0")));
    assert(res_linux.contains(yv::dist::PackageId("requests", "2.31.0")));
    assert(res_linux.contains(yv::dist::PackageId("urllib3", "2.2.0")));
    assert(!res_linux.contains(yv::dist::PackageId("pywin32", "306")));
    assert(!res_linux.contains(yv::dist::PackageId("pytest", "8.1.1")));

    // Windows: добавляется pywin32
    auto res_win = lock.to_resolution(win_env, {}, {}, {"my-app"});
    assert(res_win.contains(yv::dist::PackageId("pywin32", "306")));
    assert(res_win.contains(yv::dist::PackageId("requests", "2.31.0")));

    // Linux + extras={"http"} + groups={"dev"}
    auto res_ext = lock.to_resolution(linux_env, {"http"}, {"dev"}, {"my-app"});
    assert(res_ext.contains(yv::dist::PackageId("httpx", "0.27.0")));
    assert(res_ext.contains(yv::dist::PackageId("pytest", "8.1.1")));
    assert(!res_ext.contains(yv::dist::PackageId("orjson", "3.10.0")));

    // Проверка построения Dist для registry wheel и editable
    const auto& urllib3_dist = res_ext.resolved(yv::dist::PackageId("urllib3", "2.2.0"));
    assert(urllib3_dist.is_installable());
    assert(urllib3_dist.as_installable().is_built());
    std::cout << "[PASS] test_to_resolution_platform_and_extras\n";
}

void test_satisfies_and_preferences() {
    Lock lock = Lock_from_toml(kSampleUvLock);

    RootRequirement rp;
    rp.name = "my-app";
    rp.version = "0.1.0";
    rp.source = Source::virtual_pkg(".");
    rp.dependencies = {"requests", "pywin32"};
    rp.optional_dependencies = {"http", "speed"};
    rp.dev_dependencies = {"dev"};

    // up-to-date
    assert(lock.satisfies({rp}, ">=3.10", {"ruff>=0.4.0"}));
    // drifted requires-python
    assert(!lock.satisfies({rp}, ">=3.11", {"ruff>=0.4.0"}));
    // drifted requirements
    assert(!lock.satisfies({rp}, ">=3.10", {"ruff>=0.5.0"}));
    // drifted dependency list
    RootRequirement rp2 = rp;
    rp2.dependencies.push_back("httpx");
    assert(!lock.satisfies({rp2}, ">=3.10", {"ruff>=0.4.0"}));
    // отсутствующий корневой пакет
    RootRequirement rp_missing = rp;
    rp_missing.name = "unknown-app";
    assert(!lock.satisfies({rp_missing}, ">=3.10", {"ruff>=0.4.0"}));

    // preferences()
    auto prefs = lock.preferences();
    assert(prefs.size() == lock.packages.size());
    bool found_requests = false;
    for (const auto& pin : prefs) {
        if (pin.name == "requests") {
            assert(pin.version.to_string() == "2.31.0");
            assert(pin.source.is_registry());
            found_requests = true;
        }
    }
    assert(found_requests);
    std::cout << "[PASS] test_satisfies_and_preferences\n";
}

void test_exports() {
    Lock lock = Lock_from_toml(kSampleUvLock);

    // 1. requirements.txt с хешами, маркерами и аннотациями
    ExportOptions opt;
    opt.include_hashes = true;
    opt.include_header = true;
    opt.include_annotations = true;
    std::string reqs = export_requirements_txt(lock, opt);
    assert(reqs.find("requests==2.31.0") != std::string::npos);
    assert(reqs.find("--hash=sha256:aaaa1111") != std::string::npos);
    assert(reqs.find("--hash=sha256:bbbb2222") != std::string::npos);
    assert(reqs.find("pywin32==306 ; sys_platform == 'win32'") != std::string::npos);
    assert(reqs.find("-e packages/local-lib") != std::string::npos);
    assert(reqs.find("# via") != std::string::npos);

    // Без хешей
    ExportOptions opt_nohash = opt;
    opt_nohash.include_hashes = false;
    std::string reqs_nohash = export_requirements_txt(lock, opt_nohash);
    assert(reqs_nohash.find("--hash=") == std::string::npos);

    // 2. PEP 751 pylock.toml — валидный TOML
    std::string pylock = export_pylock_toml(lock, opt);
    auto parsed_pylock = ::toml::parse_str(pylock);
    const auto& tbl = parsed_pylock.as_table();
    assert(::toml::find<std::string>(parsed_pylock, "lock-version") == "1.0");
    assert(::toml::find<std::string>(parsed_pylock, "created-by") == "yv");
    assert(tbl.contains("packages"));

    // 3. CycloneDX 1.5 JSON SBOM — валидный JSON
    std::string cdx = export_cyclonedx(lock, opt);
    auto j = nlohmann::json::parse(cdx);
    assert(j["bomFormat"] == "CycloneDX");
    assert(j["specVersion"] == "1.5");
    assert(j["version"] == 1);
    assert(j["components"].is_array() && !j["components"].empty());
    bool found_purl = false;
    for (const auto& comp : j["components"]) {
        if (comp["purl"] == "pkg:pypi/requests@2.31.0") {
            found_purl = true;
            assert(comp["hashes"].is_array() && !comp["hashes"].empty());
        }
    }
    assert(found_purl);
    assert(j["dependencies"].is_array());
    std::cout << "[PASS] test_exports\n";
}

void test_render_tree() {
    Lock lock = Lock_from_toml(kSampleUvLock);

    // 1. Обычное дерево
    TreeOptions opt;
    opt.marker_env = make_linux_env();
    std::string t = render_tree(lock, opt);
    assert(t.find("my-app v0.1.0") != std::string::npos);
    assert(t.find("└── requests v2.31.0") != std::string::npos);
    assert(t.find("└── urllib3 v2.2.0") != std::string::npos);
    assert(t.find("pywin32 v306") == std::string::npos);

    // 2. Ограничение глубины --depth 1
    TreeOptions opt_d1 = opt;
    opt_d1.depth = 1;
    std::string t1 = render_tree(lock, opt_d1);
    assert(t1.find("requests v2.31.0") != std::string::npos);
    assert(t1.find("urllib3 v2.2.0") == std::string::npos);

    // 3. Обратное дерево --invert --prune
    TreeOptions opt_inv = opt;
    opt_inv.invert = true;
    opt_inv.prune = true;
    std::string tinv = render_tree(lock, opt_inv);
    assert(tinv.find("urllib3 v2.2.0") != std::string::npos);
    assert(tinv.find("requests v2.31.0") != std::string::npos);
    assert(tinv.find("my-app v0.1.0") != std::string::npos);

    // 4. Дедупликация `(*)` на графе с общим узлом
    Lock l2;
    Manifest m2;
    m2.members = {"root"};
    l2.manifest = m2;
    Package root;
    root.name = "root"; root.version = "0.1.0"; root.source = Source::virtual_pkg(".");
    root.dependencies = {{"a", std::nullopt, std::nullopt, {}, std::nullopt, std::nullopt},
                         {"b", std::nullopt, std::nullopt, {}, std::nullopt, std::nullopt}};
    Package a;
    a.name = "a"; a.version = "1.0.0"; a.source = Source::registry();
    a.dependencies = {{"shared", std::nullopt, std::nullopt, {}, std::nullopt, std::nullopt}};
    Package b;
    b.name = "b"; b.version = "1.0.0"; b.source = Source::registry();
    b.dependencies = {{"shared", std::nullopt, std::nullopt, {}, std::nullopt, std::nullopt}};
    Package shared;
    shared.name = "shared"; shared.version = "2.0.0"; shared.source = Source::registry();
    shared.dependencies = {{"leaf", std::nullopt, std::nullopt, {}, std::nullopt, std::nullopt}};
    Package leaf;
    leaf.name = "leaf"; leaf.version = "3.0.0"; leaf.source = Source::registry();
    l2.packages = {root, a, b, shared, leaf};

    TreeOptions opt_dedupe;
    std::string tded = render_tree(l2, opt_dedupe);
    // Второе появление shared/leaf будет помечено `(*)` (или наоборот, по порядку обхода)
    assert(tded.find("(*)") != std::string::npos);

    TreeOptions opt_nodedupe = opt_dedupe;
    opt_nodedupe.no_dedupe = true;
    std::string tnoded = render_tree(l2, opt_nodedupe);
    assert(tnoded.find("(*)") == std::string::npos);
    std::cout << "[PASS] test_render_tree\n";
}

} // namespace

int main() {
    test_parse_real_uv_lock();
    test_toml_round_trip();
    test_to_resolution_platform_and_extras();
    test_satisfies_and_preferences();
    test_exports();
    test_render_tree();
    std::cout << "All yv-lock tests passed!\n";
    return 0;
}
