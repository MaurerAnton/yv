// Модульные тесты для yv-bin-install (C++20)
// Проверяют URL-конструкцию, зеркала Astral, манифест NDJSON, раскладку кэша и offline-распаковку.

#include "yv/bin_install.hpp"
#include "yv/bin-install.hpp"
#include "yv/fs.hpp"
#include "yv/extract.hpp"

#include <cassert>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace yv::bin_install;

namespace {

// Генерация стандартной таблицы CRC-32 для записи валидного ZIP-архива без внешних утилит.
uint32_t crc32_compute(const std::string& data) {
    static uint32_t table[256];
    static bool initialized = false;
    if (!initialized) {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) {
                c = (c & 1U) ? (0xEDB88320U ^ (c >> 1)) : (c >> 1);
            }
            table[i] = c;
        }
        initialized = true;
    }
    uint32_t crc = 0xFFFFFFFFU;
    for (unsigned char b : data) {
        crc = table[(crc ^ b) & 0xFFU] ^ (crc >> 8);
    }
    return crc ^ 0xFFFFFFFFU;
}

void append_u16(std::string& buf, uint16_t v) {
    buf.push_back(static_cast<char>(v & 0xFF));
    buf.push_back(static_cast<char>((v >> 8) & 0xFF));
}

void append_u32(std::string& buf, uint32_t v) {
    buf.push_back(static_cast<char>(v & 0xFF));
    buf.push_back(static_cast<char>((v >> 8) & 0xFF));
    buf.push_back(static_cast<char>((v >> 16) & 0xFF));
    buf.push_back(static_cast<char>((v >> 24) & 0xFF));
}

// Создаёт валидный несжатый ZIP-архив с одним файлом (метод 0 = STORE).
std::string make_stored_zip(const std::string& entry_name, const std::string& payload) {
    std::string zip;
    const uint32_t crc = crc32_compute(payload);
    const uint32_t size = static_cast<uint32_t>(payload.size());
    const uint16_t name_len = static_cast<uint16_t>(entry_name.size());

    // Local file header
    const std::size_t local_offset = zip.size();
    append_u32(zip, 0x04034b50U); // signature
    append_u16(zip, 20);          // version needed
    append_u16(zip, 0);           // flags
    append_u16(zip, 0);           // method: STORE
    append_u16(zip, 0);           // mod time
    append_u16(zip, 0);           // mod date
    append_u32(zip, crc);
    append_u32(zip, size);
    append_u32(zip, size);
    append_u16(zip, name_len);
    append_u16(zip, 0);           // extra len
    zip += entry_name;
    zip += payload;

    // Central directory
    const std::size_t cd_offset = zip.size();
    append_u32(zip, 0x02014b50U); // signature
    append_u16(zip, 20);          // version made by
    append_u16(zip, 20);          // version needed
    append_u16(zip, 0);           // flags
    append_u16(zip, 0);           // method: STORE
    append_u16(zip, 0);           // mod time
    append_u16(zip, 0);           // mod date
    append_u32(zip, crc);
    append_u32(zip, size);
    append_u32(zip, size);
    append_u16(zip, name_len);
    append_u16(zip, 0);           // extra len
    append_u16(zip, 0);           // comment len
    append_u16(zip, 0);           // disk start
    append_u16(zip, 0);           // internal attrs
    append_u32(zip, 0100755U << 16); // external attrs: regular executable
    append_u32(zip, static_cast<uint32_t>(local_offset));
    zip += entry_name;

    const std::size_t cd_size = zip.size() - cd_offset;

    // End of central directory
    append_u32(zip, 0x06054b50U);
    append_u16(zip, 0);
    append_u16(zip, 0);
    append_u16(zip, 1); // total entries on disk
    append_u16(zip, 1); // total entries
    append_u32(zip, static_cast<uint32_t>(cd_size));
    append_u32(zip, static_cast<uint32_t>(cd_offset));
    append_u16(zip, 0); // comment len

    return zip;
}

std::vector<std::string> urls_to_strings(const std::vector<yv::DisplaySafeUrl>& urls) {
    std::vector<std::string> out;
    out.reserve(urls.size());
    for (const auto& u : urls) {
        out.push_back(std::string(u.as_str()));
    }
    return out;
}

void test_download_urls() {
    // UV: только канонический GitHub URL
    auto uv_urls = urls_to_strings(download_urls_with_astral_mirror(
        Binary::Uv, "0.6.0", "x86_64-unknown-linux-gnu", ArchiveFormat::TarGz, std::nullopt));
    assert(uv_urls.size() == 1);
    assert(uv_urls[0] ==
           "https://github.com/astral-sh/uv/releases/download/0.6.0/uv-x86_64-unknown-linux-gnu.tar.gz");

    // Ruff с кастомным зеркалом Astral
    auto ruff_custom = urls_to_strings(download_urls_with_astral_mirror(
        Binary::Ruff, "0.15.1", "x86_64-unknown-linux-gnu", ArchiveFormat::TarGz,
        "https://nexus.example.com/repository/releases.astral.sh/"));
    assert(ruff_custom.size() == 1);
    assert(ruff_custom[0] ==
           "https://nexus.example.com/repository/releases.astral.sh/github/ruff/releases/download/0.15.1/ruff-x86_64-unknown-linux-gnu.tar.gz");

    // Ruff с None и пустым зеркалом -> одинаково (дефолтное зеркало + GitHub)
    auto ruff_def = urls_to_strings(download_urls_with_astral_mirror(
        Binary::Ruff, "0.15.1", "x86_64-unknown-linux-gnu", ArchiveFormat::TarGz, std::nullopt));
    auto ruff_empty = urls_to_strings(download_urls_with_astral_mirror(
        Binary::Ruff, "0.15.1", "x86_64-unknown-linux-gnu", ArchiveFormat::TarGz, ""));
    assert(ruff_def == ruff_empty);

    // Ty с None / пустым зеркалом -> releases.astral.sh затем GitHub
    auto ty_def = urls_to_strings(download_urls_with_astral_mirror(
        Binary::Ty, "0.0.1", "x86_64-unknown-linux-gnu", ArchiveFormat::TarGz, std::nullopt));
    auto ty_empty = urls_to_strings(download_urls_with_astral_mirror(
        Binary::Ty, "0.0.1", "x86_64-unknown-linux-gnu", ArchiveFormat::TarGz, ""));
    assert(ty_def == ty_empty);
    assert(ty_def.size() == 2);
    assert(ty_def[0] ==
           "https://releases.astral.sh/github/ty/releases/download/0.0.1/ty-x86_64-unknown-linux-gnu.tar.gz");
    assert(ty_def[1] ==
           "https://github.com/astral-sh/ty/releases/download/0.0.1/ty-x86_64-unknown-linux-gnu.tar.gz");

    // Ty с кастомным зеркалом
    auto ty_custom = urls_to_strings(download_urls_with_astral_mirror(
        Binary::Ty, "0.0.1", "x86_64-unknown-linux-gnu", ArchiveFormat::TarGz,
        "https://nexus.example.com/repository/releases.astral.sh/"));
    assert(ty_custom.size() == 1);
    assert(ty_custom[0] ==
           "https://nexus.example.com/repository/releases.astral.sh/github/ty/releases/download/0.0.1/ty-x86_64-unknown-linux-gnu.tar.gz");

    // Yv == Uv алиас
    assert(Binary::Yv == Binary::Uv);

    std::cout << "  PASS: download_urls & Astral mirror" << std::endl;
}

void test_manifest_and_mirror_urls() {
    const std::string custom = "https://nexus.example.com/repository/releases.astral.sh/";

    auto m_ruff = urls_to_strings(manifest_urls_with_astral_mirror(Binary::Ruff, custom));
    assert(m_ruff.size() == 1);
    assert(m_ruff[0] ==
           "https://nexus.example.com/repository/releases.astral.sh/github/versions/main/v1/ruff.ndjson");

    auto m_ty = urls_to_strings(manifest_urls_with_astral_mirror(Binary::Ty, custom));
    assert(m_ty.size() == 1);
    assert(m_ty[0] ==
           "https://nexus.example.com/repository/releases.astral.sh/github/versions/main/v1/ty.ndjson");

    auto m_uv_def = urls_to_strings(manifest_urls_with_astral_mirror(Binary::Uv, std::nullopt));
    auto m_uv_empty = urls_to_strings(manifest_urls_with_astral_mirror(Binary::Uv, ""));
    assert(m_uv_def == m_uv_empty);
    assert(m_uv_def.size() == 2);

    // mirror_urls для canonical URL
    auto canonical = yv::DisplaySafeUrl::parse(
        "https://github.com/astral-sh/ty/releases/download/0.0.1/ty-x86_64-unknown-linux-gnu.tar.gz");
    auto ty_mirror_custom = urls_to_strings(mirror_urls_with_astral_mirror(Binary::Ty, canonical, custom));
    assert(ty_mirror_custom.size() == 1);
    assert(ty_mirror_custom[0] ==
           "https://nexus.example.com/repository/releases.astral.sh/github/ty/releases/download/0.0.1/ty-x86_64-unknown-linux-gnu.tar.gz");

    auto ty_mirror_def = urls_to_strings(mirror_urls_with_astral_mirror(Binary::Ty, canonical, std::nullopt));
    assert(ty_mirror_def.size() == 2);
    assert(ty_mirror_def[1] == std::string(canonical.as_str()));

    std::cout << "  PASS: manifest_urls & mirror_urls" << std::endl;
}

void test_bin_version_and_archive_format() {
    auto v_latest = BinVersion::parse("latest");
    assert(v_latest.is_latest());

    auto v_pinned = BinVersion::parse("0.6.0");
    assert(v_pinned.is_pinned());
    assert(v_pinned.to_string() == "0.6.0");

    auto v_constraint = BinVersion::parse(">=1.0,<2.0");
    assert(v_constraint.is_constraint());

    // Ограничения по умолчанию
    auto ruff_c = default_constraints(Binary::Ruff);
    assert(ruff_c.contains(yv::Version::parse("0.15.1")));
    assert(!ruff_c.contains(yv::Version::parse("0.16.0")));

    auto ty_c = default_constraints(Binary::Ty);
    assert(ty_c.contains(yv::Version::parse("0.0.1")));
    assert(!ty_c.contains(yv::Version::parse("2.0.0")));

    auto uv_c = default_constraints(Binary::Uv);
    assert(uv_c.is_empty());

    // ArchiveFormat
    assert(archive_format_extension(ArchiveFormat::Zip) == "zip");
    assert(archive_format_extension(ArchiveFormat::TarGz) == "tar.gz");
    assert(to_source_dist_extension(ArchiveFormat::Zip) == yv::filename::SourceDistExtension::Zip);
    assert(to_source_dist_extension(ArchiveFormat::TarGz) == yv::filename::SourceDistExtension::TarGz);

    std::cout << "  PASS: BinVersion & ArchiveFormat" << std::endl;
}

void test_manifest_resolution() {
    const std::string manifest =
        "{\"version\":\"1.3.0\",\"date\":\"2026-06-01T00:00:00Z\",\"artifacts\":["
        "{\"platform\":\"x86_64-unknown-linux-gnu\",\"url\":"
        "\"https://github.com/astral-sh/uv/releases/download/1.3.0/uv-x86_64-unknown-linux-gnu.tar.gz\","
        "\"archive_format\":\"tar.gz\"}]}\n"
        "{\"version\":\"1.2.3\",\"date\":\"2025-01-01T00:00:00Z\",\"artifacts\":["
        "{\"platform\":\"x86_64-unknown-linux-gnu\",\"url\":"
        "\"https://github.com/astral-sh/uv/releases/download/1.2.3/uv-x86_64-unknown-linux-gnu.tar.gz\","
        "\"archive_format\":\"tar.gz\"}]}\n";

    // Без ограничений берём первую (самую свежую) версию 1.3.0
    auto res = resolve_version_from_manifest_content(
        Binary::Uv, manifest, std::nullopt, std::nullopt, "x86_64-unknown-linux-gnu");
    assert(std::holds_alternative<ResolvedVersion>(res));
    const auto& rv = std::get<ResolvedVersion>(res);
    assert(rv.version == yv::Version::parse("1.3.0"));
    assert(rv.platform_name == "x86_64-unknown-linux-gnu");
    assert(rv.artifact_urls.size() == 1);

    // exclude_newer отсекает 1.3.0 -> возвращается 1.2.3
    auto res_cutoff = resolve_version_from_manifest_content(
        Binary::Uv, manifest, std::nullopt, "2025-06-01T00:00:00Z", "x86_64-unknown-linux-gnu");
    assert(std::holds_alternative<ResolvedVersion>(res_cutoff));
    assert(std::get<ResolvedVersion>(res_cutoff).version == yv::Version::parse("1.2.3"));

    // Неподходящее ограничение -> NoMatchingVersion
    auto res_none = resolve_version_from_manifest_content(
        Binary::Uv, manifest, yv::VersionSpecifiers::parse(">=9.0"), std::nullopt,
        "x86_64-unknown-linux-gnu");
    assert(std::holds_alternative<BinInstallError>(res_none));
    assert(std::get<BinInstallError>(res_none).kind == ErrorKind::NoMatchingVersion);

    // Некорректный JSON -> ManifestParse
    auto res_bad = resolve_version_from_manifest_content(
        Binary::Uv, "{not json}\n", std::nullopt, std::nullopt, "x86_64-unknown-linux-gnu");
    assert(std::holds_alternative<BinInstallError>(res_bad));
    assert(std::get<BinInstallError>(res_bad).kind == ErrorKind::ManifestParse);

    std::cout << "  PASS: manifest NDJSON resolution & exclude_newer" << std::endl;
}

void test_cache_layout_and_offline_extraction() {
    yv::fs_util::TempDir tmp("yv-bin-install-test-");

    // 1. Проверка layout пути кэша
    auto cache_ptr = std::make_unique<yv::cache::Cache>(tmp.path() / "cache");
    yv::cache::Cache& cache = *cache_ptr;

    auto entry = binary_cache_entry(*cache_ptr, Binary::Uv, "0.6.0", "x86_64-unknown-linux-gnu");
    fs::path expected_dir = cache.bucket(yv::cache::CacheBucket::Binaries) /
                            "uv" / "0.6.0" / "x86_64-unknown-linux-gnu";
    assert(entry.dir() == expected_dir);
    assert(entry.path().filename() == "uv");

    // 2. Подготовка локального mock ZIP-архива с бинарником uv
    const std::string payload = "#!/bin/sh\necho mock-uv-0.6.0\n";
    std::string zip_bytes = make_stored_zip("uv", payload);
    fs::path mock_zip = tmp.path() / "uv-x86_64-pc-windows-msvc.zip";
    {
        std::ofstream ofs(mock_zip, std::ios::binary);
        ofs.write(zip_bytes.data(), static_cast<std::streamsize>(zip_bytes.size()));
    }

    // Вычисляем реальный SHA-256 архива через yv-extract
    std::string expected_sha = yv::extract::sha256_file_hex(mock_zip);
    assert(expected_sha.size() == 64);

    // 3. Offline-установка через BinInstallOptions с Windows-платформой (ZIP в корне)
    yv::platform::Platform win_plat(
        yv::platform::Os::windows(),
        yv::platform::Arch(yv::platform::ArchFamily::X86_64),
        yv::platform::Libc::msvc());

    BinInstallOptions opts;
    opts.binary = Binary::Uv;
    opts.platform = win_plat;
    opts.local_archive_path = mock_zip;
    opts.expected_sha256 = "sha256:" + expected_sha;
    opts.version = BinVersion::pinned(yv::Version::parse("0.6.0"));

    // Сбрасываем кэш с тем же корнем, чтобы проверить установку путём из test
    yv::cache::Cache test_cache(tmp.path() / "offline-cache");
    fs::path installed = bin_install(opts, test_cache);
    assert(fs::is_regular_file(installed));
    assert(installed.filename().string() == "uv.exe");
    assert(installed.parent_path().filename().string() == "x86_64-pc-windows-msvc");
    assert(installed.parent_path().parent_path().filename().string() == "0.6.0");

    // Проверяем содержимое извлечённого бинарника
    {
        std::ifstream ifs(installed, std::ios::binary);
        std::string actual((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        assert(actual == payload);
    }

    // 4. find_installed_binary находит установленный бинарник
    auto found = find_installed_binary(test_cache, Binary::Uv, "0.6.0", "x86_64-pc-windows-msvc");
    assert(found.has_value() && *found == installed);

    // 5. find_or_install_binary переиспользует кэш без повторного скачивания
    fs::path reused = find_or_install_binary(opts, test_cache);
    assert(reused == installed);

    // 6. Проверка несовпадения SHA-256
    BinInstallOptions bad_opts = opts;
    bad_opts.expected_sha256 = std::string(64, '0');
    bool threw_checksum = false;
    try {
        yv::cache::Cache fresh_cache(tmp.path() / "bad-checksum-cache");
        (void)bin_install(bad_opts, fresh_cache);
    } catch (const BinInstallError& e) {
        threw_checksum = (e.kind == ErrorKind::ChecksumMismatch);
    }
    assert(threw_checksum);

    // 7. Проверка вспомогательных функций совместимости (bin_dir / list_bins / uninstall_bin)
    fs::path fake_venv = tmp.path() / "venv";
    fs::path bdir = bin_dir(fake_venv.string());
    assert(bdir == fake_venv / "bin");
    fs::create_directories(bdir);
    {
        std::ofstream f(bdir / "ruff-shim");
        f << "#!/bin/sh\n";
    }
    auto bins = list_bins(fake_venv.string());
    assert(bins.size() == 1 && bins[0] == "ruff-shim");
    assert(uninstall_bin("ruff-shim", fake_venv.string()));
    assert(list_bins(fake_venv.string()).empty());

    std::cout << "  PASS: cache layout, offline ZIP extraction, SHA-256 & helpers" << std::endl;
}

} // namespace

int main() {
    std::cout << "=== Bin Install Test Suite ===" << std::endl;
    test_download_urls();
    test_manifest_and_mirror_urls();
    test_bin_version_and_archive_format();
    test_manifest_resolution();
    test_cache_layout_and_offline_extraction();
    std::cout << "=== ALL TESTS PASSED ===" << std::endl;
    return 0;
}
