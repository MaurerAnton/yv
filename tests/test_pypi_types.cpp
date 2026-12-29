// Юнит-тесты yv-pypi-types: хеши, CoreMetadata, SimpleJson/PEP 792,
// DirectUrl/PEP 610, EntryPoint, ParsedUrl и Conflicts.

#include "yv/pypi_types.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

#include <nlohmann/json.hpp>

using namespace yv::pypi;
using yv::DisplaySafeUrl;
using yv::ExtraName;
using yv::GroupName;
using yv::PackageName;

namespace {

int failures = 0;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            std::cerr << "FAILED [" << __LINE__ << "]: " #cond << std::endl; \
            ++failures;                                                      \
        }                                                                    \
    } while (0)

void test_hash_digest() {
    const std::string hello = "hello";
    auto md5_h = HashDigest::parse("md5=5D41402ABC4B2A76B9719D911017C592");
    CHECK(md5_h.algorithm() == HashAlgorithm::Md5);
    CHECK(md5_h.digest() == "5d41402abc4b2a76b9719d911017c592");
    CHECK(md5_h.verify_bytes(hello));
    CHECK(md5_h.to_string() == "md5=5d41402abc4b2a76b9719d911017c592");

    auto sha256_h = HashDigest::parse(
        "sha256=2cf24dba5fb0a30e26e83b2ac5b9e29e1b161e5c1fa7425e73043362938b9824");
    CHECK(sha256_h.verify_bytes(hello));
    CHECK(sha256_h.decode().size() == 32 && sha256_h.decode()[0] == 0x2c);

    auto sha384_h = HashDigest::parse(
        "sha384=59e1748777448c69de6b800d7a33bbfb9ff1b463e44354c3553bcdb9c666fa90125a3c79f90397bdf5f6a13de828684f");
    CHECK(sha384_h.verify_bytes(hello));

    auto sha512_h = HashDigest::parse(
        "sha512=9b71d224bd62f3785d96d46ad3ea3d73319bfbc2890caadae2dff72519673ca72323c3d99ba5c11d7c7acc6e14b8c5da0c4663475c2e5c3adef46f73bcdec043");
    CHECK(sha512_h.verify_bytes(hello));

    auto blake_h = HashDigest::parse(
        "blake2b=0e5751c026e543b2e8ab2eb06099daa1d1e5df47778f7787faab45cdf12fe3a8");
    CHECK(blake_h.verify_bytes(std::string_view("")));

    CHECK(std::holds_alternative<HashError>(HashDigest::try_parse("sha999=abc")));
    CHECK(std::holds_alternative<HashError>(HashDigest::try_parse("sha256=deadbeef")));

    auto frag = HashDigest::parse_url_fragment("subdirectory=src&sha256=" + sha256_h.digest());
    CHECK(frag.has_value() && *frag == sha256_h);

    HashDigests hd = HashDigests::from_simple_hashes({
        {"md5", std::string(md5_h.digest())},
        {"sha256", std::string(sha256_h.digest())},
        {"unknown", "deadbeef"},
    });
    CHECK(!hd.is_empty() && hd.len() == 2);
    CHECK(hd.has_algorithm(HashAlgorithm::Sha256) && !hd.has_algorithm(HashAlgorithm::Sha512));
    CHECK(HashDigests::matches(hd, {sha256_h}) && !HashDigests::matches(hd, {sha384_h}));

    const auto tmp = std::filesystem::temp_directory_path() / "yv_pypi_hash_test.bin";
    { std::ofstream out(tmp, std::ios::binary); out.write("hello", 5); }
    CHECK(sha256_h.verify_file(tmp) && !md5_h.verify_bytes("world"));
    std::filesystem::remove(tmp);

    Hashes hs;
    hs.insert(sha256_h);
    hs.insert(md5_h);
    auto j = hs.to_json();
    CHECK(j["sha256"] == sha256_h.digest() && Hashes::from_json(j) == hs);
}

void test_core_metadata() {
    const std::string raw =
        "Metadata-Version: 2.3\r\n"
        "Name: Demo-Pkg\r\n"
        "Version: 1.2.3\r\n"
        "Summary: Demo package\r\n"
        "Keywords: one, two, three\r\n"
        "Author: Alice\n  Smith\r\n"
        "Requires-Python: >=3.9\r\n"
        "Requires-Dist: requests>=2.0\n  ; python_version >= \"3.9\"\r\n"
        "Provides-Extra: dev\r\n"
        "Project-URL: Homepage, https://example.com\r\n"
        "Project-URL: Source, https://github.com/example/demo\r\n"
        "Classifier: Programming Language :: Python :: 3\r\n"
        "Dynamic: version\r\n"
        "\r\n"
        "Long description body\nSecond line.\r\n";

    CoreMetadata meta = CoreMetadata::parse(raw);
    CHECK(meta.metadata_version == "2.3" && meta.name == "Demo-Pkg" && meta.version == "1.2.3");
    CHECK(meta.summary == "Demo package" && meta.author == "Alice Smith");
    CHECK(meta.requires_python == ">=3.9" && meta.requires_dist.size() == 1);
    CHECK(meta.requires_dist[0] == "requests>=2.0 ; python_version >= \"3.9\"");
    CHECK(meta.provides_extra == std::vector<std::string>{"dev"});
    CHECK(meta.project_urls.size() == 2 && meta.project_urls[0].first == "Homepage");
    CHECK(meta.dynamic == std::vector<std::string>{"version"});
    CHECK(meta.description == "Long description body\nSecond line.\r\n");

    CoreMetadata reparsed = CoreMetadata::parse(meta.to_string());
    CHECK(reparsed.name == meta.name && reparsed.version == meta.version &&
          reparsed.requires_dist == meta.requires_dist &&
          reparsed.project_urls == meta.project_urls);

    ResolutionMetadata rm = ResolutionMetadata::from_core_metadata(meta);
    CHECK(rm.name.as_str() == "demo-pkg" && rm.version.to_string() == "1.2.3");
    CHECK(rm.requires_dist.size() == 1 && rm.provides_extra.size() == 1 && rm.dynamic);

    const std::string pyproj =
        "[project]\nname = \"MyProj\"\nversion = \"0.5.0\"\n"
        "requires-python = \">=3.10\"\ndependencies = [\"click>=8\"]\n"
        "[project.optional-dependencies]\ntest = [\"pytest>=8\"]\n";
    ResolutionMetadata from_toml = ResolutionMetadata::from_pyproject_toml(pyproj);
    CHECK(from_toml.name.as_str() == "myproj" && from_toml.version.to_string() == "0.5.0");
    CHECK(from_toml.requires_python.has_value() && from_toml.requires_dist.size() == 2);
    CHECK(from_toml.provides_extra.size() == 1 && from_toml.provides_extra[0].as_str() == "test");
    CHECK(ResolutionMetadata::from_json(from_toml.to_json()) == from_toml);

    auto kws = Keywords::parse("alpha, beta; gamma");
    CHECK(kws.values.size() == 3 && kws.as_metadata() == "alpha,beta,gamma");
}

void test_simple_json() {
    CHECK(project_status::status_from_str("active") == project_status::Status::Active);
    CHECK(project_status::status_from_str("archived") == project_status::Status::Archived);
    CHECK(project_status::status_from_str("quarantined") == project_status::Status::Quarantined);
    CHECK(project_status::status_from_str("deprecated") == project_status::Status::Deprecated);
    CHECK(!project_status::status_from_str("unknown").has_value());

    auto ps_empty = project_status::ProjectStatus::from_json(nlohmann::json::parse("{}"));
    CHECK(ps_empty.status == project_status::Status::Active && !ps_empty.reason.has_value());

    auto ps_arch = project_status::ProjectStatus::from_json(
        nlohmann::json::parse(R"({"status":"archived","reason":"No longer maintained"})"));
    CHECK(ps_arch.status == project_status::Status::Archived &&
          ps_arch.reason && ps_arch.reason->str() == "No longer maintained");

    auto ps_unk = project_status::ProjectStatus::from_json(
        nlohmann::json::parse(R"({"status":"unknown","reason":"Future"})"));
    CHECK(ps_unk.status == project_status::Status::Active && ps_unk.reason.has_value());

    const std::string body = R"({
        "meta": {"api-version": "1.4"},
        "project-status": {"status": "deprecated", "reason": "Use replacement"},
        "versions": ["1.0.0", "2.0.0"],
        "files": [
            {
                "filename": "demo-2.0.0-py3-none-any.whl",
                "hashes": {"sha256": "2cf24dba5fb0a30e26e83b2ac5b9e29e1b161e5c1fa7425e73043362938b9824"},
                "requires-python": ">=3.9", "size": 1234,
                "upload-time": "2024-05-01T12:30:00Z",
                "url": "https://files.pythonhosted.org/packages/demo-2.0.0-py3-none-any.whl",
                "yanked": "broken build",
                "core-metadata": {"sha256": "2cf24dba5fb0a30e26e83b2ac5b9e29e1b161e5c1fa7425e73043362938b9824"}
            },
            {
                "filename": "demo-1.0.0.tar.gz",
                "hashes": {"md5": "5d41402abc4b2a76b9719d911017c592"},
                "url": "https://files.pythonhosted.org/packages/demo-1.0.0.tar.gz",
                "yanked": false, "core-metadata": true
            }
        ]
    })";
    SimpleJson sj = SimpleJson::parse(body);
    CHECK(sj.meta_version == "1.4" && sj.project_status.status == project_status::Status::Deprecated);
    CHECK(sj.versions.size() == 2 && sj.files.size() == 2);
    CHECK(sj.files[0].is_yanked() && sj.files[0].yanked->kind == Yanked::Kind::Reason);
    CHECK(sj.files[0].upload_time_tp.has_value());
    CHECK(!sj.files[1].is_yanked() && sj.files[1].core_metadata->is_available);
    CHECK(sj.files[0].core_metadata->kind == CoreMetadataField::Kind::Hashes);

    SimpleJson sj2 = SimpleJson::from_json(sj.to_json());
    CHECK(sj2.meta_version == sj.meta_version && sj2.project_status == sj.project_status);
    CHECK(sj2.files.size() == 2 && sj2.files[0].hashes == sj.files[0].hashes &&
          sj2.files[0].is_yanked() && !sj2.files[1].is_yanked());
}

void test_direct_url_and_entry_points() {
    auto d_local = DirectUrl::parse_json(
        R"({"url":"file:///home/user/project","dir_info":{"editable":true}})");
    CHECK(d_local.is_local_directory() && d_local.dir_info.editable);
    CHECK(DirectUrl::from_json(d_local.to_json()) == d_local);

    auto d_arch = DirectUrl::parse_json(
        R"({"url":"https://user:pass@example.com/pkg-1.0.whl?sig=abc","archive_info":{"hash":"sha256=2cf24dba5fb0a30e26e83b2ac5b9e29e1b161e5c1fa7425e73043362938b9824"},"subdirectory":"sub"})");
    CHECK(d_arch.is_archive());
    auto j_arch = d_arch.to_json();
    CHECK(j_arch["url"] == "https://example.com/pkg-1.0.whl?sig=abc" && j_arch["subdirectory"] == "sub");
    CHECK(DirectUrl::from_json(j_arch).archive_info.hash == d_arch.archive_info.hash);

    auto d_vcs = DirectUrl::parse_json(
        R"({"url":"https://user:pass@example.com/project.git?download=1","vcs_info":{"vcs":"git","commit_id":"abcdef1234","requested_revision":"main","git_lfs":true},"subdirectory":"src","path":"dist/pkg.whl"})");
    CHECK(d_vcs.is_vcs() && d_vcs.vcs_info.commit_id == "abcdef1234" &&
          d_vcs.vcs_info.requested_revision == "main" && d_vcs.vcs_info.git_lfs == true);
    auto j_vcs = d_vcs.to_json();
    CHECK(j_vcs["url"] == "https://example.com/project.git?download=1" &&
          j_vcs["vcs_info"]["vcs"] == "git" && j_vcs["path"] == "dist/pkg.whl");
    auto rt_vcs = DirectUrl::from_json(j_vcs);
    CHECK(rt_vcs.is_vcs() && rt_vcs.vcs_info == d_vcs.vcs_info &&
          rt_vcs.subdirectory == d_vcs.subdirectory && rt_vcs.path == d_vcs.path);

    const std::string ep_txt =
        "[console_scripts]\nuv = uv.cli:main\n  pytest = pytest:console_main  \n"
        "\n[gui_scripts]\nmy-gui = myapp.gui:run\n";
    auto eps = EntryPoint::parse_entry_points_txt(ep_txt);
    CHECK(eps.size() == 3 && eps[0].group == "console_scripts" && eps[0].name == "uv");
    CHECK(eps[1].value == "pytest:console_main" && eps[2].group == "gui_scripts");
    CHECK(EntryPoint::parse_entry_points_txt(EntryPoint::format_entry_points_txt(eps)) == eps);

    auto mod = ModuleName::parse("foo.bar.baz");
    auto prefs = mod.prefixes();
    CHECK(prefs.size() == 3 && prefs[0].to_string() == "foo" &&
          prefs[1].to_string() == "foo.bar" && prefs[2].to_string() == "foo.bar.baz");
    CHECK(std::holds_alternative<ModuleNameParseError>(ModuleName::try_parse("foo-bar")));
    CHECK(std::holds_alternative<ModuleNameParseError>(ModuleName::try_parse("")));
}

void test_parsed_url_and_conflicts() {
    auto arch = ParsedUrl::parse(DisplaySafeUrl::parse(
        "https://files.pythonhosted.org/packages/demo-1.0.tar.gz#subdirectory=sub"));
    CHECK(arch.is_archive() &&
          std::get<ParsedArchiveUrl>(arch.variant()).subdirectory == std::filesystem::path("sub"));

    auto git_parsed = ParsedUrl::parse(DisplaySafeUrl::parse(
        "git+https://github.com/example/repo.git@main"));
    CHECK(git_parsed.is_git());

    auto dir_parsed = ParsedUrl::parse(DisplaySafeUrl::parse("file:///tmp/my-project#editable=true"));
    CHECK(dir_parsed.is_directory() &&
          std::get<ParsedDirectoryUrl>(dir_parsed.variant()).editable == true &&
          dir_parsed.is_editable());

    auto vp = VerbatimParsedUrl::parse("https://example.com/pkg.whl");
    CHECK(vp.parsed_url.is_archive());

    const std::string toml_str =
        "[tool.uv.conflicts]\n"
        "my-pkg = [[\"extra1\", \"extra2\"], [\"group:dev\", \"group:test\"]]\n";
    Conflicts conflicts = Conflicts::parse_toml_table(toml_str);
    CHECK(conflicts.size() == 2);
    CHECK(conflicts.contains(PackageName::parse("my-pkg"),
                             ConflictKind::make_extra(ExtraName::parse("extra1"))));
    CHECK(conflicts.contains(PackageName::parse("my-pkg"),
                             ConflictKind::make_group(GroupName::parse("dev"))));
    CHECK(Conflicts::from_json(conflicts.to_json()) == conflicts);

    DependencyGroups dg;
    GroupName g_all = GroupName::parse("all");
    GroupName g_dev = GroupName::parse("dev");
    GroupName g_test = GroupName::parse("test");
    dg.entries.push_back({g_all, {DependencyGroupSpecifier::include("dev"),
                                  DependencyGroupSpecifier::include("test")}});
    dg.entries.push_back({g_dev, {}});
    dg.entries.push_back({g_test, {}});
    conflicts.expand_transitive_group_includes(PackageName::parse("my-pkg"), dg);
    CHECK(conflicts.contains(PackageName::parse("my-pkg"), ConflictKind::make_group(g_all)));
    CHECK(conflicts.size() == 4);
}

void test_supported_environments_and_resolver_env() {
    auto se = SupportedEnvironments::from_json(
        nlohmann::json::parse(R"(["sys_platform == 'linux'", "python_version >= '3.10'"])"));
    CHECK(se.size() == 2 && se.to_json().size() == 2);

    auto se_single = SupportedEnvironments::from_json(
        nlohmann::json::parse(R"("sys_platform == 'darwin'")"));
    CHECK(se_single.size() == 1);

    ResolverMarkerEnvironment env;
    env.implementation_name = "cpython";
    env.implementation_version = "3.12.3";
    env.os_name = "posix";
    env.platform_machine = "x86_64";
    env.platform_python_implementation = "CPython";
    env.platform_release = "6.1.0";
    env.platform_system = "Linux";
    env.platform_version = "#1 SMP";
    env.python_full_version = "3.12.3";
    env.python_version = "3.12";
    env.sys_platform = "linux";

    CHECK(ResolverMarkerEnvironment::from_json(env.to_json()) == env);
    CHECK(!env.cache_key().empty() && env.to_marker_environment().has_value());
}

} // namespace

int main() {
    test_hash_digest();
    test_core_metadata();
    test_simple_json();
    test_direct_url_and_entry_points();
    test_parsed_url_and_conflicts();
    test_supported_environments_and_resolver_env();
    if (failures == 0) {
        std::cout << "All test_pypi_types tests passed!" << std::endl;
        return 0;
    }
    std::cerr << failures << " test(s) failed." << std::endl;
    return 1;
}
