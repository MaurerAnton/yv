#include "yv/distribution_types.hpp"
#include "yv/metadata.hpp"
#include "yv/pep440.hpp"
#include "yv/pypi_types.hpp"

#include <cassert>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

using namespace yv;
using namespace yv::dist;

// ============================================================
// Базовые тесты (обратная совместимость)
// ============================================================

void test_file_creation() {
    File f("numpy-1.26.0-cp310-cp310-manylinux_x86_64.whl", 12345678, "abc123def456");
    assert(f.filename() == "numpy-1.26.0-cp310-cp310-manylinux_x86_64.whl");
    assert(f.size() == 12345678);
    assert(f.sha256() == "abc123def456");
    assert(f.to_string().find("numpy") != std::string::npos);
}

void test_index_url_pypi_and_parse() {
    auto idx = IndexUrl::pypi();
    assert(idx.url() == "https://pypi.org/simple/");
    assert(!idx.is_file());
    assert(idx.is_default_pypi());

    auto parsed = IndexUrl::parse("https://example.com/simple/");
    assert(parsed.url() == "https://example.com/simple/");
    assert(parsed.scheme() == IndexUrl::Scheme::Https);

    auto http_idx = IndexUrl::parse("http://localhost:8080/simple");
    assert(http_idx.scheme() == IndexUrl::Scheme::Http);
    assert(http_idx.normalized().url() == "http://localhost:8080/simple/");

    auto file_idx = IndexUrl::parse("file:///tmp/wheels");
    assert(file_idx.is_file());
    assert(file_idx.scheme() == IndexUrl::Scheme::File);
}

void test_index_and_locations() {
    IndexName nm(std::string("My-Custom_Index--1"));
    assert(nm.name() == "my-custom-index-1");

    Index custom(IndexUrl::parse("https://custom.example/simple/"),
                 true, false, true, std::nullopt, IndexFormat::Simple,
                 std::nullopt, {404, 410}, nm);
    assert(custom.authenticate);
    assert(custom.ignores_error_code(404));
    assert(!custom.ignores_error_code(500));
    assert(custom.name().has_value() && custom.name()->name() == "my-custom-index-1");

    IndexLocations locs(Index(IndexUrl::pypi(), false, true, true),
                        {custom}, {}, false);
    assert(locs.indexes().size() == 2);
    assert(locs.index_urls().front().is_default_pypi());
    assert(locs.allows_index(IndexUrl::parse("https://custom.example/simple/")));
    assert(locs.index_by_name(nm).has_value());

    locs.set_no_index(true);
    assert(locs.indexes().empty());
    assert(!locs.allows_index(IndexUrl::pypi()));
}

void test_source_dist_and_built_dists() {
    assert(source_dist_extension_str(SourceDistExtension::TarGz) == ".tar.gz");
    assert(source_dist_extension_str(SourceDistExtension::Zip) == ".zip");
    assert(source_dist_extension_str(SourceDistExtension::TarXz) == ".tar.xz");
    assert(source_dist_extension_str(SourceDistExtension::Tar) == ".tar");

    RegistryBuiltWheel wheel;
    wheel.filename = "requests-2.28.0-py3-none-any.whl";
    wheel.file = std::make_shared<File>(wheel.filename, 102400, "hash123");
    wheel.index = IndexUrl::pypi();
    assert(wheel.to_string().find("requests") != std::string::npos);

    auto bd_reg = BuiltDist::registry({wheel});
    assert(bd_reg.is_registry());
    assert(!bd_reg.is_direct_url());
    assert(bd_reg.version().has_value() && bd_reg.version()->to_string() == "2.28.0");

    auto bd_url = BuiltDist::direct_url("pkg-1.0-py3-none-any.whl",
                                        "https://example.com/pkg-1.0-py3-none-any.whl",
                                        "/tmp/pkg.whl");
    assert(bd_url.is_direct_url());
    assert(bd_url.as_direct_url().filename == "pkg-1.0-py3-none-any.whl");
    assert(bd_url.is_local() == false);

    auto bd_path = BuiltDist::path("local.whl", "/path/to/local.whl", "file:///path/to/local.whl");
    assert(bd_path.is_path());
    assert(bd_path.as_path().install_path == "/path/to/local.whl");
    assert(bd_path.is_local());

    SourceDist sd;
    DirectorySourceDist dir;
    dir.name = "mypkg";
    dir.install_path = "/src/mypkg";
    dir.editable = true;
    sd.inner() = dir;
    assert(sd.is_directory());
    assert(sd.is_editable());
    assert(sd.is_local());
    assert(sd.name().value_or("") == "mypkg");

    Dist d(sd);
    assert(d.is_source() && d.is_editable() && d.is_local());
}

void test_ids_and_prioritized_dist() {
    PackageId id("numpy", "1.26.0");
    assert(id.name() == "numpy");
    assert(id.version() == "1.26.0");
    assert(id.to_string() == "numpy-1.26.0");
    assert(PackageId("numpy", "1.26.0") == id);
    assert(PackageId("numpy", "1.26.0") != PackageId("scipy", "1.11.0"));

    VersionId vid("numpy", Version::parse("1.26.0"));
    assert(vid.to_string() == "numpy-1.26.0");
    assert(VersionId::Hash{}(vid) == VersionId::Hash{}(vid));

    auto res_url = ResourceId::from_url("https://pypi.org/simple/numpy/");
    auto res_path = ResourceId::from_path("/tmp/numpy.whl");
    assert(res_url.is_url() && res_path.is_path());

    DistributionId did(id, res_url);
    assert(did.short_hash().size() == 16);
    assert(did.digest().size() == 64);
    assert(did.short_hash() == DistributionId(id, res_url).short_hash());

    PrioritizedDist low(Dist(BuiltDist::registry({})), 1, CompatibleDistKind::Built);
    PrioritizedDist high(Dist(BuiltDist::path("a.whl", "/a.whl", "file:///a.whl")),
                         10, CompatibleDistKind::LocalBuilt);
    assert(low < high);
    assert(high.is_built());
    assert(high.has_built());
}

// ============================================================
// ExcludeNewer RFC 3339 и per-package overrides
// ============================================================

void test_exclude_newer() {
    ExcludeNewer unset;
    assert(!unset.is_set());

    auto parsed = ExcludeNewer::parse_rfc3339("2024-06-01T12:00:00Z");
    assert(parsed.has_value() && parsed->is_set());
    auto before = ExcludeNewer::parse_rfc3339("2024-05-01T00:00:00Z");
    auto after = ExcludeNewer::parse_rfc3339("2024-07-01T00:00:00Z");
    assert(before.has_value() && after.has_value());
    assert(parsed->is_excluded(after->cutoff()));
    assert(!parsed->is_excluded(before->cutoff()));
    assert(!parsed->is_excluded(std::nullopt));
    assert(ExcludeNewer::format_rfc3339(parsed->cutoff()) == "2024-06-01T12:00:00Z");

    // Переопределение даты для конкретного пакета.
    auto pkg = PackageName::parse("special-pkg");
    auto override_ts = ExcludeNewer::parse_rfc3339("2025-01-01T00:00:00Z").value();
    ExcludeNewer with_override(parsed->cutoff(), {{pkg, override_ts.cutoff()}});
    auto mid = ExcludeNewer::parse_rfc3339("2024-08-01T00:00:00Z").value();
    auto later = ExcludeNewer::parse_rfc3339("2025-02-01T00:00:00Z").value();
    assert(with_override.is_excluded(mid.cutoff()));          // исключается по умолчанию
    assert(!with_override.is_excluded(pkg, mid.cutoff()));    // разрешено переопределением
    assert(with_override.is_excluded(pkg, later.cutoff()));   // позже переопределения — исключено
}

// ============================================================
// InstalledDist / CachedDist / ResolvedDist
// ============================================================

void test_installed_and_cached() {
    auto ver = Version::parse("1.2.3");
    auto tmp_root = std::filesystem::temp_directory_path() / "yv-test-dist-1234";
    std::filesystem::create_directories(tmp_root / "numpy-1.2.3.dist-info");
    {
        std::ofstream out(tmp_root / "numpy-1.2.3.dist-info" / "METADATA");
        out << "Metadata-Version: 2.1\nName: numpy\nVersion: 1.2.3\n";
    }
    {
        std::ofstream out(tmp_root / "numpy-1.2.3.dist-info" / "INSTALLER");
        out << "uv\n";
    }

    auto inst = InstalledDist::registry("numpy", ver, tmp_root / "numpy-1.2.3.dist-info");
    assert(inst.is_registry());
    assert(!inst.is_editable());
    assert(inst.installer().value_or("") == "uv");
    auto meta = inst.read_metadata();
    assert(meta.has_value() && meta->name == "numpy" && meta->version == "1.2.3");

    auto req = yv::Requirement::parse("numpy>=1.0,<2.0");
    assert(inst.satisfies(req));
    auto req_bad = yv::Requirement::parse("numpy>=2.0");
    assert(!inst.satisfies(req_bad));

    auto durl = yv::pypi::DirectUrl::local_directory(
        DisplaySafeUrl::parse_relaxed("file:///src/numpy"), true);
    auto inst_ed = InstalledDist::direct_url("numpy", ver, tmp_root / "numpy-1.2.3.dist-info", durl);
    assert(inst_ed.is_direct_url());
    assert(inst_ed.is_editable());
    assert(inst_ed.direct_url().has_value());

    auto egg = InstalledDist::egg_info_file("legacy", ver, tmp_root / "legacy.egg-info");
    assert(egg.is_egg_info());

    CachedDist cached = CachedDist::registry("numpy", ver, tmp_root / "numpy.whl");
    assert(cached.is_registry());
    assert(cached.name() == "numpy");
    assert(cached.version() == ver);

    CachedDist legacy_cached("/tmp/x.whl", CachedDistKind::Registry,
                             std::chrono::system_clock::now());
    assert(legacy_cached.path() == "/tmp/x.whl");
    assert(legacy_cached.is_fresh());

    ResolvedDist rd_inst(inst);
    assert(rd_inst.is_installed() && rd_inst.is_local());
    assert(rd_inst.version().value_or(ver) == ver);

    ResolvedDist rd_built(Dist(BuiltDist::path("a.whl", "/a.whl", "file:///a.whl")));
    assert(rd_built.is_installable() && rd_built.is_local());

    std::filesystem::remove_all(tmp_root);
}

// ============================================================
// RequiresPython / ConfigSettings / RequirementSource / Resolution
// ============================================================

void test_requires_python_and_config() {
    RequiresPython rp(">=3.8,<3.13");
    assert(rp.is_satisfied_by("3.10"));
    assert(!rp.is_satisfied_by("3.7"));
    assert(!rp.is_satisfied_by("3.13"));
    assert(rp.lower_bound().has_value() && rp.lower_bound()->to_string() == "3.8");

    RequiresPython rp_sub(">=3.9,<3.12");
    assert(rp_sub.is_contained_by(rp));
    assert(!rp.is_contained_by(rp_sub));

    auto narrowed = rp.narrow(RequiresPython(">=3.10"));
    assert(narrowed.is_satisfied_by("3.11"));
    assert(!narrowed.is_satisfied_by("3.9"));
    assert(!narrowed.marker_tree().is_true());

    ConfigSettings cs;
    cs.insert("build-option", "--foo");
    cs.insert("build-option", "--bar");
    assert(cs.get("build-option").size() == 2);
    assert(cs.get_last("build-option").value_or("") == "--bar");
    auto parsed_cs = ConfigSettings::parse_arg("cmake.define.FOO=BAR");
    assert(parsed_cs.get_last("cmake.define.FOO").value_or("") == "BAR");
    auto round_cs = ConfigSettings::from_json(cs.to_json());
    assert(round_cs == cs);

    auto src_url = RequirementSource::url("https://example.com/pkg.tar.gz", "sub");
    assert(src_url.is_url() && src_url.subdirectory().value_or("") == "sub");
    auto git_url = yv::git::GitUrl::parse_or_throw("https://github.com/org/repo.git@main");
    auto src_git = RequirementSource::git(git_url, "pkg");
    assert(src_git.is_git() && src_git.subdirectory().value_or("") == "pkg");

    Resolution res;
    assert(res.is_empty() && res.len() == 0);
    res.add_package(PackageId("numpy", "1.26.0"), Dist());
    assert(res.len() == 1 && !res.is_empty());
    assert(res.contains(PackageId("numpy", "1.26.0")));
    res.add_requirement(yv::dist::Requirement(yv::Requirement::parse("numpy>=1.0"), src_url));
    assert(res.requirements().size() == 1);
    assert(res.distributions().size() == 1);
}

// ============================================================
// yv-metadata: DistInfoStem, read_flat_wheel_metadata, валидация
// ============================================================

void test_metadata_validation() {
    using namespace yv::metadata;

    auto stem_res = DistInfoStem::parse("my_pkg-1.2.3.dist-info");
    assert(std::holds_alternative<DistInfoStem>(stem_res));
    const auto& stem = std::get<DistInfoStem>(stem_res);
    assert(stem.name.as_str() == "my-pkg");
    assert(stem.version.to_string() == "1.2.3");

    auto dir = std::filesystem::temp_directory_path() / "my_pkg-1.2.3.dist-info";
    std::filesystem::create_directories(dir);
    {
        std::ofstream out(dir / "METADATA");
        out << "Metadata-Version: 2.1\nName: my-pkg\nVersion: 1.2.3\nRequires-Dist: requests>=2\n";
    }
    auto flat = read_flat_wheel_metadata(dir);
    assert(std::holds_alternative<yv::pypi::CoreMetadata>(flat));
    assert(std::get<yv::pypi::CoreMetadata>(flat).name == "my-pkg");

    // Несоответствие версии.
    yv::pypi::CoreMetadata bad_ver;
    bad_ver.name = "my-pkg";
    bad_ver.version = "2.0.0";
    auto err = validate_metadata(stem, bad_ver, "my_pkg-1.2.3-py3-none-any.whl");
    assert(err.has_value() && err->kind == MetadataError::Kind::VersionMismatch);

    // Несоответствие имени.
    yv::pypi::CoreMetadata bad_name;
    bad_name.name = "other-pkg";
    bad_name.version = "1.2.3";
    auto err2 = validate_metadata(stem, bad_name, "my_pkg-1.2.3-py3-none-any.whl");
    assert(err2.has_value() && err2->kind == MetadataError::Kind::NameMismatch);

    // Отсутствие каталога/файла METADATA.
    auto missing = read_flat_wheel_metadata(dir / "missing.dist-info");
    assert(std::holds_alternative<MetadataError>(missing));
    assert(std::get<MetadataError>(missing).kind == MetadataError::Kind::MissingDistInfo);

    std::filesystem::remove_all(dir);
}

void test_origin_and_hash_policy() {
    assert(origin_str(Origin::Registry) == "registry");
    assert(origin_str(Origin::DirectUrl) == "direct-url");
    assert(origin_str(Origin::Local) == "local");
    assert(origin_str(Origin::Git) == "git");
    assert(origin_str(Origin::Workspace) == "workspace");

    assert(hash_policy_str(HashPolicy::None) == "none");
    assert(hash_policy_str(HashPolicy::Generate) == "generate");
    assert(hash_policy_str(HashPolicy::Require) == "require");
    assert(hash_policy_str(HashPolicy::Verify) == "validate");
    assert(hash_policy_str(HashPolicy::Validate) == "validate");
}

int main() {
    std::cout << "=== Distribution Types & Metadata Test Suite ===" << std::endl;
    std::cout << "--- Base & Index ---" << std::endl;
    test_file_creation();
    test_index_url_pypi_and_parse();
    test_index_and_locations();
    std::cout << "--- Dist & IDs ---" << std::endl;
    test_source_dist_and_built_dists();
    test_ids_and_prioritized_dist();
    std::cout << "--- ExcludeNewer ---" << std::endl;
    test_exclude_newer();
    std::cout << "--- Installed / Cached / Resolved ---" << std::endl;
    test_installed_and_cached();
    std::cout << "--- RequiresPython / Config / Resolution ---" << std::endl;
    test_requires_python_and_config();
    std::cout << "--- Metadata Validation ---" << std::endl;
    test_metadata_validation();
    test_origin_and_hash_policy();
    std::cout << "\n=== ALL TESTS PASSED ===" << std::endl;
    return 0;
}
