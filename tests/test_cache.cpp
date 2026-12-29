#include "yv/cache.hpp"
#include <cassert>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

using namespace yv::cache;
namespace fs = std::filesystem;

void test_buckets_and_paths() {
    // Проверяем все канонические имена корзин upstream uv-cache 0.14.0
    assert(to_str(CacheBucket::Wheels) == "wheels-v8");
    assert(to_str(CacheBucket::SourceDistributions) == "sdists-v11");
    assert(to_str(CacheBucket::FlatIndex) == "flat-index-v7");
    assert(to_str(CacheBucket::Git) == "git-v2");
    assert(to_str(CacheBucket::Interpreter) == "interpreter-v6");
    assert(to_str(CacheBucket::Simple) == "simple-v28");
    assert(to_str(CacheBucket::Archive) == "archive-v0");
    assert(to_str(CacheBucket::ArchiveMetadata) == "archive-metadata-v0");
    assert(to_str(CacheBucket::Files) == "files-v0");
    assert(to_str(CacheBucket::Builds) == "builds-v0");
    assert(to_str(CacheBucket::Environments) == "environments-v2");
    assert(to_str(CacheBucket::Python) == "python-v1");
    assert(to_str(CacheBucket::Binaries) == "binaries-v0");
    assert(to_str(CacheBucket::Osv) == "osv-v1");

    // ArchiveFiles: шардирование по первым 2 символам
    ArchiveFiles af("/tmp/cache/files-v0");
    auto fp = af.file("abcdef1234567890");
    assert(fp.parent_path().filename() == "ab");
    assert(fp.filename() == "abcdef1234567890");

    // CacheEntry / CacheShard
    CacheShard shard("/cache/wheels-v8/pypi/foo");
    CacheEntry entry = shard.entry("foo-1.0.whl");
    assert(entry.path() == fs::path("/cache/wheels-v8/pypi/foo/foo-1.0.whl"));
    assert(entry.dir() == fs::path("/cache/wheels-v8/pypi/foo"));
    CacheEntry meta = entry.with_file("metadata.msgpack");
    assert(meta.path() == fs::path("/cache/wheels-v8/pypi/foo/metadata.msgpack"));
    assert(entry.shard().path() == entry.dir());

    std::cout << "  PASS: CacheBucket names, ArchiveFiles, CacheEntry/CacheShard" << std::endl;
}

void test_archive_id_and_link() {
    // Уникальность и валидность ArchiveId
    ArchiveId id1;
    ArchiveId id2;
    assert(id1 != id2);
    assert(id1.str().size() == 16);

    ArchiveId from_dig = ArchiveId::from_digest("deadbeef01234567");
    assert(from_dig.str() == "deadbeef01234567");

    // Round-trip ArchiveLink как в upstream test_link_round_trip
    ArchiveLink link = ArchiveLink::create(id1);
    std::string s = link.to_string();
    auto parsed = ArchiveLink::parse(s);
    assert(parsed.has_value());
    assert(parsed->id == link.id);
    assert(parsed->version == link.version);

    // Невалидные строки (паритет с test_link_deserialize)
    assert(ArchiveLink::parse("archive-v0/foo").has_value());
    assert(!ArchiveLink::parse("archive/foo").has_value());
    assert(!ArchiveLink::parse("v1/foo").has_value());
    assert(!ArchiveLink::parse("archive-v0/").has_value());

    std::cout << "  PASS: ArchiveId & ArchiveLink" << std::endl;
}

void test_refresh_policies() {
    Timestamp t1 = Timestamp::now();
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    Timestamp t2 = Timestamp::now();

    // from_args
    auto r_none = Refresh::from_args(std::nullopt, {});
    assert(r_none.kind == RefreshKind::None);
    assert(!r_none.must_revalidate());

    auto r_all = Refresh::from_args(true, {});
    assert(r_all.kind == RefreshKind::All);
    assert(r_all.must_revalidate());

    auto r_pkgs = Refresh::from_args(std::nullopt, {"requests", "flask"});
    assert(r_pkgs.kind == RefreshKind::Packages);
    assert(r_pkgs.contains_package("requests"));
    assert(!r_pkgs.contains_package("numpy"));

    // combine: Packages + All => All с максимальным timestamp
    auto r_comb1 = Refresh::packages(std::vector<std::string>{"a"}, std::vector<std::filesystem::path>{}, t1).combine(Refresh::all(t2));
    assert(r_comb1.kind == RefreshKind::All);
    assert(r_comb1.timestamp == t2);

    // combine: Packages + Packages => объединение пакетов
    auto r_comb2 = Refresh::packages(std::vector<std::string>{"a"}, std::vector<std::filesystem::path>{}, t1).combine(Refresh::packages(std::vector<std::string>{"b"}, std::vector<std::filesystem::path>{}, t2));
    assert(r_comb2.kind == RefreshKind::Packages);
    assert(r_comb2.contains_package("a"));
    assert(r_comb2.contains_package("b"));
    assert(r_comb2.timestamp == t2);

    // is_fresh
    assert(r_none.is_fresh(t1));
    assert(!Refresh::all(t2).is_fresh(t1));
    assert(Refresh::all(t2).is_fresh(t2));

    // PhysicalBytes::combine (паритет с upstream тестом)
    auto m2 = PhysicalBytes::measured(2);
    auto m3 = PhysicalBytes::measured(3);
    auto l2 = PhysicalBytes::lower_bound(2);
    auto l3 = PhysicalBytes::lower_bound(3);
    auto un = PhysicalBytes::unavailable();
    assert(m2.combine(m3) == PhysicalBytes::measured(5));
    assert(l2.combine(m3) == PhysicalBytes::lower_bound(5));
    assert(m2.combine(l3) == PhysicalBytes::lower_bound(5));
    assert(l2.combine(l3) == PhysicalBytes::lower_bound(5));
    assert(l2.combine(un) == un);
    assert(un.combine(m3) == un);

    std::cout << "  PASS: Refresh policies & PhysicalBytes" << std::endl;
}

void test_cache_init_and_links() {
    yv::fs_util::TempDir dir("yv-cache-test-");
    fs::path root = dir.path() / "cache";

    Cache cache(root);
    cache.init();

    // CACHEDIR.TAG и .gitignore (паритет с upstream create_base_files)
    assert(fs::exists(root / "CACHEDIR.TAG"));
    assert(yv::fs_util::has_cachedir_tag(root));
    assert(fs::exists(root / ".gitignore"));
    assert(fs::exists(root / "sdists-v11" / ".gitignore"));
    assert(fs::exists(root / "sdists-v11" / ".git"));

    // into_cleanup проверяет CACHEDIR.TAG
    auto cleanup_opt = cache.into_cleanup(false);
    assert(cleanup_opt.has_value());

    // Временный кэш
    Cache temp_cache = Cache::temp();
    assert(temp_cache.is_temporary());
    assert(yv::fs_util::has_cachedir_tag(temp_cache.root()));

    // Ссылки на архивы и замена (паритет с test_replace_archive_link)
    fs::path link = root / "my_link";
    for (int i = 0; i < 2; ++i) {
        ArchiveId id;
        fs::path arch = cache.archive(id);
        fs::create_directories(arch);
        cache.create_link(id, link);
        auto resolved = cache.resolve_link(link);
        assert(resolved == fs::canonical(arch));
    }

    // persist: перенос временного каталога в archive-v0 и создание ссылки
    fs::path tmp_extract = dir.path() / "extracted_dir";
    fs::create_directories(tmp_extract);
    {
        std::ofstream f(tmp_extract / "file.txt");
        f << "cached payload";
    }
    fs::path link_dest = root / "wheels-v8" / "pypi" / "pkg" / "unpacked";
    ArchiveId persisted_id = cache.persist(tmp_extract, link_dest);
    assert(fs::exists(cache.archive(persisted_id) / "file.txt"));
    assert(fs::is_symlink(link_dest));
    assert(cache.resolve_link(link_dest) == fs::canonical(cache.archive(persisted_id)));

    // wheel_dir / venv_dir / build_dir
    WheelCache wc = WheelCache::index("0123456789abcdef");
    assert(wc.root() == fs::path("index") / "0123456789abcdef");
    assert(wc.wheel_dir("requests") == fs::path("index") / "0123456789abcdef" / "requests");
    {
        auto vdir = cache.venv_dir();
        assert(fs::is_directory(vdir.path()));
    }
    {
        auto bdir = cache.build_dir();
        assert(fs::is_directory(bdir.path()));
    }

    std::cout << "  PASS: Cache init, CACHEDIR.TAG, persist & links" << std::endl;
}

void test_freshness_and_size() {
    yv::fs_util::TempDir dir("yv-cache-fresh-");
    Cache cache(dir.path() / "cache");

    Timestamp before = Timestamp::now();
    std::this_thread::sleep_for(std::chrono::milliseconds(10));

    auto e = cache.entry(CacheBucket::Simple, "pypi", "demo.rkyv");
    fs::create_directories(e.dir());
    {
        std::ofstream f(e.path());
        f << "simple-metadata";
    }

    // Без Refresh всё свежее
    assert(cache.freshness(e) == Freshness::Fresh);

    // С Refresh::All(before) запись создана после cutoff -> Fresh
    Cache c_all = Cache::from_settings(false, dir.path() / "cache");
    c_all.with_refresh(Refresh::all(before));
    assert(c_all.freshness(e) == Freshness::Fresh);

    // С будущим cutoff -> Stale
    Timestamp future = Timestamp::now();
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    future = Timestamp::now();
    Cache c_future = Cache::from_settings(false, dir.path() / "cache");
    c_future.with_refresh(Refresh::all(future));
    assert(c_future.freshness(e) == Freshness::Stale);

    // Отсутствующая запись -> Missing
    auto missing_entry = cache.entry(CacheBucket::Simple, "pypi", "nope.rkyv");
    assert(c_future.freshness(missing_entry) == Freshness::Missing);

    // Размер кэша > 0
    auto sz = cache.size();
    assert(sz.num_files >= 1);
    assert(sz.total_bytes >= 15);

    std::cout << "  PASS: Cache freshness & size accounting" << std::endl;
}

void test_prune_safety_and_clear() {
    yv::fs_util::TempDir dir("yv-cache-prune-");
    fs::path root = dir.path() / "cache";
    Cache cache(root);
    cache.init();

    // Внешний каталог-жертва для проверки, что prune не следует по симлинкам
    fs::path victim = dir.path() / "victim-dir";
    fs::create_directories(victim);
    {
        std::ofstream f(victim / "payload.txt");
        f << "important";
    }

    // 1. Симлинк в environments-v2
    fs::path env_bucket = cache.bucket(CacheBucket::Environments);
    fs::create_directories(env_bucket);
    fs::create_symlink(victim, env_bucket / "escape");

    // 2. Симлинк в archive-v0 (неиспользуемый)
    fs::path archive_bucket = cache.bucket(CacheBucket::Archive);
    fs::create_directories(archive_bucket);
    fs::create_symlink(victim, archive_bucket / "escape_arch");

    // 3. Устаревшая корзина
    fs::create_directories(root / "wheels-v0");

    // 4. Осиротевший файл в builds-v0
    fs::create_directories(cache.bucket(CacheBucket::Builds));
    {
        std::ofstream f(cache.bucket(CacheBucket::Builds) / "tmpfile");
        f << "tmp";
    }

    // Удерживаем .lock, который должен сохраниться
    {
        std::ofstream f(root / ".lock");
        f << "";
    }

    NullCleanReporter reporter;
    Removal summary = cache.prune(false, reporter);

    assert(summary.num_files == 3);  // escape, escape_arch, tmpfile
    assert(summary.num_dirs >= 1);
    assert(fs::is_directory(victim));
    assert(fs::exists(victim / "payload.txt"));
    assert(!fs::exists(env_bucket / "escape"));
    assert(!fs::exists(archive_bucket / "escape_arch"));
    assert(!fs::exists(root / "wheels-v0"));
    assert(fs::exists(root / ".lock"));
    assert(fs::exists(root / "CACHEDIR.TAG"));

    // Тест CI-очистки: не следует по симлинку в wheels-v8
    fs::path wheels_bucket = cache.bucket(CacheBucket::Wheels);
    fs::create_directories(wheels_bucket);
    fs::create_symlink(victim, wheels_bucket / "escape");
    Removal ci_summary = cache.prune(true, reporter);
    assert(ci_summary.num_files == 1);
    assert(fs::is_directory(victim));
    assert(fs::exists(victim / "payload.txt"));
    assert(!fs::exists(wheels_bucket / "escape"));

    // clear() очищает содержимое, но сохраняет .lock и CACHEDIR.TAG
    Removal cleared = cache.clear(reporter);
    assert(cleared.num_files >= 0);
    assert(fs::exists(root / ".lock"));
    assert(fs::exists(root / "CACHEDIR.TAG"));

    std::cout << "  PASS: prune symlink safety, CI prune & clear" << std::endl;
}

void test_remove_package() {
    yv::fs_util::TempDir dir("yv-cache-remove-");
    fs::path root = dir.path() / "cache";
    Cache cache(root);
    cache.init();

    // Создаём кэшированную запись колеса и ссылку на архив
    fs::path wheel_pkg_dir = cache.bucket(CacheBucket::Wheels) / "pypi" / "requests";
    fs::create_directories(wheel_pkg_dir);
    fs::path archive_id_str = "0123456789abcdef";
    fs::path arch_dir = cache.bucket(CacheBucket::Archive) / archive_id_str;
    fs::create_directories(arch_dir);
    fs::create_symlink(arch_dir, wheel_pkg_dir / "unpacked");

    // Другой пакет не должен быть затронут
    fs::path other_pkg_dir = cache.bucket(CacheBucket::Wheels) / "pypi" / "flask";
    fs::create_directories(other_pkg_dir);

    // Simple кэш
    fs::path simple_dir = cache.bucket(CacheBucket::Simple) / "pypi";
    fs::create_directories(simple_dir);
    {
        std::ofstream f(simple_dir / "requests.rkyv");
        f << "data";
    }

    NullCleanReporter reporter;
    Removal rem = cache.remove("requests", reporter);

    assert(rem.num_files >= 1);
    assert(!fs::exists(wheel_pkg_dir));
    assert(!fs::exists(simple_dir / "requests.rkyv"));
    assert(!fs::exists(arch_dir));  // осиротевший архив удалён
    assert(fs::exists(other_pkg_dir));  // flask остался

    std::cout << "  PASS: Cache::remove package & orphan archive cleanup" << std::endl;
}

int main() {
    std::cout << "=== Cache Test Suite ===" << std::endl;
    test_buckets_and_paths();
    test_archive_id_and_link();
    test_refresh_policies();
    test_cache_init_and_links();
    test_freshness_and_size();
    test_prune_safety_and_clear();
    test_remove_package();
    std::cout << "=== ALL TESTS PASSED ===" << std::endl;
    return 0;
}
