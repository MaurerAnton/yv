#include "yv/extract.hpp"
#include "yv/fs.hpp"
#include <cassert>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>
#include <zlib.h>

using namespace yv::extract;
namespace fs = std::filesystem;

// ============================================================================
// Вспомогательные конструкторы архивов в памяти
// ============================================================================

namespace {

void append_u16_le(std::string& out, uint16_t v) {
    out.push_back(static_cast<char>(v & 0xff));
    out.push_back(static_cast<char>((v >> 8) & 0xff));
}

void append_u32_le(std::string& out, uint32_t v) {
    out.push_back(static_cast<char>(v & 0xff));
    out.push_back(static_cast<char>((v >> 8) & 0xff));
    out.push_back(static_cast<char>((v >> 16) & 0xff));
    out.push_back(static_cast<char>((v >> 24) & 0xff));
}

/// Построить валидный ZIP-архив (метод stored=0) с корректным CRC32 и центральным каталогом.
std::string make_stored_zip(const std::vector<std::pair<std::string, std::string>>& files) {
    // Используем OpenSSL/zlib CRC32 через собственный вызов? В тестах zlib доступен через transitive link.
    // Вычислим CRC32 стандартным полиномом IEEE 802.3.
    auto crc32_ieee = [](const std::string& data) -> uint32_t {
        uint32_t crc = 0xFFFFFFFFu;
        for (unsigned char c : data) {
            crc ^= c;
            for (int i = 0; i < 8; ++i) {
                crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
            }
        }
        return ~crc;
    };

    std::string out;
    std::string cd;

    for (const auto& [name, content] : files) {
        uint32_t crc = crc32_ieee(content);
        uint32_t offset = static_cast<uint32_t>(out.size());
        uint16_t name_len = static_cast<uint16_t>(name.size());
        uint32_t size = static_cast<uint32_t>(content.size());

        // Local file header (0x04034b50)
        append_u32_le(out, 0x04034b50u);
        append_u16_le(out, 20);       // version needed
        append_u16_le(out, 0);        // flags
        append_u16_le(out, 0);        // method = stored
        append_u16_le(out, 0);        // time
        append_u16_le(out, 0);        // date
        append_u32_le(out, crc);
        append_u32_le(out, size);     // compressed size
        append_u32_le(out, size);     // uncompressed size
        append_u16_le(out, name_len);
        append_u16_le(out, 0);        // extra len
        out += name;
        out += content;

        // Central directory entry (0x02014b50)
        append_u32_le(cd, 0x02014b50u);
        append_u16_le(cd, 0x031E);    // version made by (Unix, 3.0)
        append_u16_le(cd, 20);        // version needed
        append_u16_le(cd, 0);         // flags
        append_u16_le(cd, 0);         // method = stored
        append_u16_le(cd, 0);         // time
        append_u16_le(cd, 0);         // date
        append_u32_le(cd, crc);
        append_u32_le(cd, size);
        append_u32_le(cd, size);
        append_u16_le(cd, name_len);
        append_u16_le(cd, 0);         // extra
        append_u16_le(cd, 0);         // comment
        append_u16_le(cd, 0);         // disk start
        append_u16_le(cd, 0);         // internal attrs
        append_u32_le(cd, 0x81A40000u); // external attrs (0644 << 16)
        append_u32_le(cd, offset);
        cd += name;
    }

    uint32_t cd_offset = static_cast<uint32_t>(out.size());
    uint32_t cd_size = static_cast<uint32_t>(cd.size());
    out += cd;

    // End of central directory (0x06054b50)
    append_u32_le(out, 0x06054b50u);
    append_u16_le(out, 0);
    append_u16_le(out, 0);
    append_u16_le(out, static_cast<uint16_t>(files.size()));
    append_u16_le(out, static_cast<uint16_t>(files.size()));
    append_u32_le(out, cd_size);
    append_u32_le(out, cd_offset);
    append_u16_le(out, 0);
    return out;
}

/// Построить валидный несжатый TAR-архив (ustar) в памяти.
std::string make_tar(const std::vector<std::pair<std::string, std::string>>& files) {
    std::string out;
    for (const auto& [name, content] : files) {
        char hdr[512];
        std::memset(hdr, 0, sizeof(hdr));
        std::memcpy(hdr, name.data(), std::min<std::size_t>(name.size(), 100));
        std::snprintf(hdr + 100, 8, "%07o", 0644);
        std::snprintf(hdr + 108, 8, "%07o", 0);
        std::snprintf(hdr + 116, 8, "%07o", 0);
        std::snprintf(hdr + 124, 12, "%011llo", static_cast<unsigned long long>(content.size()));
        std::snprintf(hdr + 136, 12, "%011o", 0);
        std::memset(hdr + 148, ' ', 8);
        hdr[156] = '0';
        std::memcpy(hdr + 257, "ustar", 6);
        std::memcpy(hdr + 263, "00", 2);

        unsigned int sum = 0;
        for (unsigned char c : std::string_view(hdr, 512)) sum += c;
        std::snprintf(hdr + 148, 8, "%06o", sum);
        hdr[154] = '\0';
        hdr[155] = ' ';

        out.append(hdr, 512);
        out += content;
        std::size_t rem = (512 - (content.size() % 512)) % 512;
        out.append(rem, '\0');
    }
    // Два нулевых блока конца архива
    out.append(1024, '\0');
    return out;
}

fs::path write_bytes(const fs::path& p, const std::string& data) {
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out.write(data.data(), static_cast<std::streamsize>(data.size()));
    out.close();
    return p;
}

} // namespace

// ============================================================================
// Тесты
// ============================================================================

void test_detect() {
    assert(detect("file.tar.gz") == ArchiveFormat::TarGz);
    assert(detect("file.zip") == ArchiveFormat::Zip);
    assert(detect("file.tar.bz2") == ArchiveFormat::TarBz2);
    assert(detect("file.tar.xz") == ArchiveFormat::TarXz);
    assert(detect("file.tar") == ArchiveFormat::Tar);
    assert(detect("file.tgz") == ArchiveFormat::TarGz);
    assert(detect("file.tar.zst") == ArchiveFormat::TarZst);
    assert(detect("file.tar.lzma") == ArchiveFormat::TarLzma);

    // Магические байты
    const uint8_t zip_magic[] = {'P', 'K', 3, 4};
    assert(detect_from_magic(zip_magic, 4) == ArchiveFormat::Zip);
    const uint8_t gz_magic[] = {0x1f, 0x8b};
    assert(detect_from_magic(gz_magic, 2) == ArchiveFormat::TarGz);
    const uint8_t bz2_magic[] = {'B', 'Z', 'h'};
    assert(detect_from_magic(bz2_magic, 3) == ArchiveFormat::TarBz2);
    const uint8_t xz_magic[] = {0xfd, '7', 'z', 'X', 'Z', 0x00};
    assert(detect_from_magic(xz_magic, 6) == ArchiveFormat::TarXz);
    const uint8_t zst_magic[] = {0x28, 0xb5, 0x2f, 0xfd};
    assert(detect_from_magic(zst_magic, 4) == ArchiveFormat::TarZst);
    std::cout << "  PASS: archive format detection" << std::endl;
}

void test_archive_member_validation() {
    // Допустимые имена
    validate_archive_member_name("normal.txt");
    validate_archive_member_name("__init__.py");
    validate_archive_member_name("fine i guess.py");
    validate_archive_member_name("\xF0\x9F\x8C\x88.py");  // emoji

    // Нормализация безопасных путей
    assert(SanitizedArchivePath::from_archive_member("module.py")->path().generic_string() == "module.py");
    assert(SanitizedArchivePath::from_archive_member("package/module.py")->path().generic_string() == "package/module.py");
    assert(SanitizedArchivePath::from_archive_member("package/../module.py")->path().generic_string() == "module.py");
    assert(SanitizedArchivePath::from_archive_member("package/./subdir//module.py")->path().generic_string() == "package/subdir/module.py");
    assert(SanitizedArchivePath::from_archive_member("./package/module.py")->path().generic_string() == "package/module.py");
    assert(SanitizedArchivePath::from_archive_member("package//subdir/")->path().generic_string() == "package/subdir");
    assert(SanitizedArchivePath::from_archive_member("package/module.py/.")->path().generic_string() == "package/module.py");

    // Отклонение путей вне корня
    assert(!SanitizedArchivePath::from_archive_member("../module.py").has_value());
    assert(!SanitizedArchivePath::from_archive_member("package/../../module.py").has_value());
    assert(!SanitizedArchivePath::from_archive_member("/module.py").has_value());
    assert(!SanitizedArchivePath::from_archive_member("C:module.py").has_value());
    assert(!SanitizedArchivePath::from_archive_member("C:/module.py").has_value());

    // Недопустимые имена (управляющие символы и пустое)
    auto expect_extract_error = [](const std::string& bad) {
        bool thrown = false;
        try {
            (void)SanitizedArchivePath::from_archive_member(bad);
        } catch (const ExtractError& e) {
            thrown = (e.reason == ExtractError::Kind::EmptyFilename ||
                      e.reason == ExtractError::Kind::UnacceptableFilename);
        }
        assert(thrown);
    };
    expect_extract_error("");
    expect_extract_error("bad\nname.py");
    expect_extract_error("tab\tname.py");
    expect_extract_error("ctrl\x01name.py");

    // Проверка симлинков
    assert(is_symlink_target_safe("pkg/link", "target.txt", "/tmp"));
    assert(is_symlink_target_safe("pkg/sub/link", "../target.txt", "/tmp"));
    assert(is_symlink_target_safe("pkg/link", "sub/target.txt", "/tmp"));
    assert(!is_symlink_target_safe("pkg/link", "../../escape.txt", "/tmp"));
    assert(!is_symlink_target_safe("link", "../escape.txt", "/tmp"));
    assert(!is_symlink_target_safe("pkg/link", "/etc/passwd", "/tmp"));

    std::cout << "  PASS: archive member path validation & Zip-Slip defense" << std::endl;
}

void test_hashes() {
    // RFC / известные тестовые векторы
    assert(sha256_hex("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    assert(sha256_hex("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");

    {
        Hasher h(HashAlgorithm::Sha256);
        h.update("ab");
        h.update("c");
        assert(h.finalize_hex() == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    }
    {
        Hasher h(HashAlgorithm::Md5);
        h.update("abc");
        assert(h.finalize_hex() == "900150983cd24fb0d6963f7d28e17f72");
    }
    {
        Hasher h(HashAlgorithm::Blake2b256);
        h.update("abc");
        assert(h.finalize_hex() == "bddd813c634239723171ef3fee98579b94964e3bb1cb3e427262c8c068d52319");
    }

    // BLAKE3: пустая строка (официальный вектор)
    assert(blake3_to_hex(blake3_hash("")) ==
           "af1349b9f5f9a1a6a0404dea36dcc9499bcb25c9adc112b7cc9a93cae41f3262");
    std::cout << "  PASS: streaming hashes (SHA-256/MD5/BLAKE2b-256/BLAKE3)" << std::endl;
}

void test_dirhash() {
    // Нормализация путей dirhash
    assert(normalize_dirhash_path("foo") == "foo");
    assert(normalize_dirhash_path("foo/") == "foo");
    assert(normalize_dirhash_path("./foo") == "foo");
    assert(normalize_dirhash_path("././foo/bar///") == "foo/bar");
    assert(normalize_dirhash_path("foo//bar") == "foo/bar");
    assert(normalize_dirhash_path("foo/./bar") == "foo/bar");
    assert(normalize_dirhash_path("foo/bar/..") == "foo");
    assert(normalize_dirhash_path("foo/bar/../../baz") == "baz");

    auto expect_err = [](const std::string& bad) {
        bool threw = false;
        try {
            (void)normalize_dirhash_path(bad);
        } catch (const ExtractError&) {
            threw = true;
        }
        assert(threw);
    };
    expect_err("");
    expect_err("/");
    expect_err("/foo");
    expect_err("..");
    expect_err("foo/..");
    expect_err("foo/bar/../../../baz");

    // Закреплённый вектор из upstream uv-extract/src/dirhash.rs
    auto tree = DirhashTree{};
    tree.add_file("a.txt", blake3_hash("hello"));
    tree.update_file("b/c.txt", blake3_hash("goodbye"));
    tree.add_empty_dir("b/d");
    const std::string expected_root =
        "e508467d129e0d19cefa96527f5f6cb3760530be4d931c527f2818a0dff5d517";
    assert(blake3_to_hex(tree.hash()) == expected_root);

    // Совпадение dirhash_path на диске с DirhashTree
    yv::fs_util::TempDir tmp("yv-dirhash-");
    fs::create_directories(tmp.path() / "b" / "d");
    write_bytes(tmp.path() / "a.txt", "hello");
    write_bytes(tmp.path() / "b" / "c.txt", "goodbye");

    auto fs_hash = dirhash_path(tmp.path());
    assert(blake3_to_hex(fs_hash) == expected_root);
    // Dirhash файла равен blake3_hash его содержимого
    assert(dirhash_path(tmp.path() / "a.txt") == blake3_hash("hello"));

    std::cout << "  PASS: dirhash determinism & upstream vector" << std::endl;
}

void test_zip_and_tar_extraction() {
    yv::fs_util::TempDir work("yv-extract-test-");

    // --- ZIP ---
    auto zip_path = work.path() / "sample-1.0.zip";
    write_bytes(zip_path, make_stored_zip({
        {"pkg/__init__.py", "print('hello')\n"},
        {"pkg/data.txt", "hello world"},
        {"pkg/empty_dir/", ""},
    }));

    // list_contents / list_entries / read_file_from_archive
    auto contents = list_contents(zip_path.string());
    assert(contents.size() == 3);
    auto entries = list_entries(zip_path);
    assert(entries.size() == 3);
    auto read_back = read_file_from_archive(zip_path, "pkg/data.txt");
    assert(read_back.has_value() && *read_back == "hello world");
    auto missing = read_file_from_archive(zip_path, "pkg/does_not_exist.txt");
    assert(!missing.has_value());

    // Потоковое извлечение с хешированием
    auto dest = work.path() / "out_zip";
    ExtractOptions opts;
    opts.compute_hashes = true;
    auto res = extract_zip(zip_path, dest, opts);
    assert(res.extracted_files.size() == 2);
    assert(res.total_bytes == std::string("print('hello')\n").size() + std::string("hello world").size());
    assert(res.sha256_hex == sha256_file_hex(zip_path));
    assert(res.dirhash_tree.has_value());
    assert(res.top_level_dir.has_value());
    assert(res.top_level_dir->filename() == "pkg");
    assert(blake3_to_hex(res.dirhash_tree->hash()) == blake3_to_hex(dirhash_path(dest)));

    // strip_components = 1
    auto dest_strip = work.path() / "out_zip_stripped";
    ExtractOptions strip_opts;
    strip_opts.strip_components = 1;
    auto res_strip = extract_archive_with_options(zip_path, dest_strip, strip_opts);
    assert(fs::exists(dest_strip / "__init__.py"));
    assert(fs::exists(dest_strip / "data.txt"));
    assert(fs::is_directory(dest_strip / "empty_dir"));
    assert(res_strip.extracted_files.size() == 2);

    // Обратная совместимость extract / extract_archive
    auto dest_compat = work.path() / "out_compat";
    assert(extract(zip_path.string(), dest_compat.string(), ArchiveFormat::Zip));
    assert(fs::exists(dest_compat / "pkg" / "data.txt"));
    assert(extract_archive(zip_path.string(), (work.path() / "out_compat2").string()));

    // extract_to_temp_and_persist
    auto builds = work.path() / "builds";
    auto persisted = extract_to_temp_and_persist(zip_path, builds);
    assert(persisted.top_level_dir.has_value());
    assert(fs::exists(*persisted.top_level_dir / "data.txt"));

    // --- Zip-Slip защита ---
    auto evil_zip = work.path() / "evil.zip";
    write_bytes(evil_zip, make_stored_zip({{"../evil.txt", "pwned"}}));
    auto evil_dest = work.path() / "out_evil";
    bool rejected = false;
    try {
        (void)extract_zip(evil_zip, evil_dest);
    } catch (const ExtractError& e) {
        rejected = (e.reason == ExtractError::Kind::UnsafePath);
    }
    assert(rejected);
    assert(!fs::exists(work.path() / "evil.txt"));

    // --- TAR ---
    auto tar_path = work.path() / "sample-2.0.tar";
    write_bytes(tar_path, make_tar({
        {"sample-2.0/README.txt", "tar content"},
        {"sample-2.0/sub/file.txt", "nested"},
    }));

    auto tar_dest = work.path() / "out_tar";
    ExtractOptions tar_opts;
    tar_opts.compute_hashes = true;
    auto tar_res = extract_tar(tar_path, tar_dest, tar_opts);
    assert(tar_res.extracted_files.size() == 2);
    assert(tar_res.top_level_dir.has_value());
    assert(tar_res.top_level_dir->filename() == "sample-2.0");
    assert(blake3_to_hex(tar_res.dirhash_tree->hash()) == blake3_to_hex(dirhash_path(tar_dest)));

    // strip_component
    auto top = strip_component(tar_dest);
    assert(top.filename() == "sample-2.0");

    auto readme = read_file_from_archive(tar_path, "sample-2.0/README.txt");
    assert(readme.has_value() && *readme == "tar content");

    std::cout << "  PASS: ZIP/TAR extraction, hashing, strip, read & Zip-Slip" << std::endl;
}

void test_gzip_tar_extraction() {
    // Проверка extract_archive на реальном .tar.gz через сжатие zlib gzip вручную
    // (проверяет нативный libarchive / gzopen путь)
    yv::fs_util::TempDir work("yv-targz-test-");
    auto tar_bytes = make_tar({{"demo-1.0/hello.txt", "hello gzip"}});
    auto gz_path = work.path() / "demo-1.0.tar.gz";

    // Используем gz-поток через zlib (доступно благодаря ZLIB::ZLIB)
    gzFile gz = gzopen(gz_path.c_str(), "wb");
    assert(gz != nullptr);
    assert(gzwrite(gz, tar_bytes.data(), static_cast<unsigned int>(tar_bytes.size())) ==
           static_cast<int>(tar_bytes.size()));
    gzclose(gz);

    assert(detect_format(gz_path) == ArchiveFormat::TarGz);
    auto dest = work.path() / "out_gz";
    ExtractOptions opts;
    opts.compute_hashes = true;
    auto res = extract_archive_with_options(gz_path, dest, opts);
    assert(res.top_level_dir.has_value());
    assert(res.top_level_dir->filename() == "demo-1.0");
    auto content = read_file_from_archive(gz_path, "demo-1.0/hello.txt");
    assert(content.has_value() && *content == "hello gzip");
    assert(blake3_to_hex(res.dirhash_tree->hash()) == blake3_to_hex(dirhash_path(dest)));

    std::cout << "  PASS: .tar.gz magic detection & extraction" << std::endl;
}

int main() {
    std::cout << "=== Extract Test Suite ===" << std::endl;
    test_detect();
    test_archive_member_validation();
    test_hashes();
    test_dirhash();
    test_zip_and_tar_extraction();
    test_gzip_tar_extraction();
    std::cout << "=== ALL TESTS PASSED ===" << std::endl;
    return 0;
}
