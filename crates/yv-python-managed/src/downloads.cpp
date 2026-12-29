// yv-python-managed: зеркала, URL-формирование, скачивание и распаковка управляемого Python
// Паритет с upstream crates/uv-python-managed/src/downloads.rs
// Требование: ZERO std::system / ZERO popen — libcurl + yv::extract + yv::fs_util::LockedFile.

#include "yv/python_managed.hpp"

#include "yv/extract.hpp"
#include "yv/fs.hpp"
#include "yv/platform.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <system_error>
#include <vector>

#include <curl/curl.h>

namespace yv::python {

namespace {

constexpr const char* kCpythonDownloadsUrlPrefix =
    "https://github.com/astral-sh/python-build-standalone/releases/download/";
constexpr const char* kCpythonMirrorSuffix =
    "/github/python-build-standalone/releases/download/";
constexpr const char* kDefaultAstralMirror = "https://github.com/astral-sh";
constexpr const char* kPypyDownloadsUrlPrefix = "https://downloads.python.org/pypy/";
constexpr const char* kGraalpyDownloadsUrlPrefix =
    "https://github.com/oracle/graalpython/releases/download/";
constexpr const char* kInstallationCompleteMarker = "INSTALLATION_COMPLETE";
constexpr const char* kInstallationLockFile = ".lock";

std::optional<std::string> env_nonempty(const char* name) {
    const char* v = std::getenv(name);
    if (v && *v) return std::string(v);
    return std::nullopt;
}

std::string trim_trailing_slashes(std::string s) {
    while (!s.empty() && s.back() == '/') s.pop_back();
    return s;
}

// Заменить подстроку префикса с проверкой совпадения
std::optional<std::string> strip_prefix(std::string_view s, std::string_view prefix) {
    if (s.size() >= prefix.size() && s.substr(0, prefix.size()) == prefix) {
        return std::string(s.substr(prefix.size()));
    }
    return std::nullopt;
}

// Callback записи данных libcurl в FILE*
size_t curl_write_file_cb(void* ptr, size_t size, size_t nmemb, void* userdata) {
    FILE* fp = static_cast<FILE*>(userdata);
    if (!fp) return 0;
    return std::fwrite(ptr, size, nmemb, fp);
}

// URL-кодирование сегмента пути (для '+', пробелов и т.п. в тегах сборки)
std::string url_encode_filename(std::string_view name) {
    std::string out;
    out.reserve(name.size());
    for (unsigned char c : name) {
        if (c == '+' || c == ' ' || c == '#' || c == '?' || c == '%') {
            char buf[4];
            std::snprintf(buf, sizeof(buf), "%%%02X", static_cast<unsigned>(c));
            out += buf;
        } else {
            out.push_back(static_cast<char>(c));
        }
    }
    return out;
}

// Сформировать имя архива python-build-standalone для конкретной платформы
std::string pbs_platform_triple(const platform::Platform& p) {
    return p.python_download_triple();
}

// Получить платформу по умолчанию для сборки загрузки
std::variant<platform::Platform, ManagedPythonError> resolve_platform(
    const PythonDownloadRequest& request) {
    if (request.os && request.arch) {
        // Построить platform::Platform из полей запроса
        auto plat_res = platform::Platform::from_parts(
            request.os->to_string(),
            request.arch->to_string(),
            request.libc ? request.libc->to_string() : std::string());
        if (auto* p = std::get_if<platform::Platform>(&plat_res)) {
            return *p;
        }
        return ManagedPythonError(
            ManagedPythonError::Kind::UnsupportedPlatform,
            std::string("Invalid platform in Python download request: ") +
                std::get<platform::Error>(plat_res).what());
    }
    auto host = platform::Platform::from_env();
    if (auto* p = std::get_if<platform::Platform>(&host)) {
        return *p;
    }
    return ManagedPythonError(
        ManagedPythonError::Kind::UnsupportedPlatform,
        std::string("Failed to detect host platform: ") + std::get<platform::Error>(host).what());
}

} // namespace

// ============================================================================
// PythonInstallMirror
// ============================================================================

PythonInstallMirror PythonInstallMirror::from_env(
    std::optional<std::string> cpython_override,
    std::optional<std::string> pypy_override,
    std::optional<std::string> graalpy_override) {
    PythonInstallMirror m;
    if (cpython_override) {
        m.cpython = std::move(cpython_override);
    } else {
        m.cpython = env_nonempty("UV_PYTHON_INSTALL_MIRROR");
        if (!m.cpython) m.cpython = env_nonempty("YV_PYTHON_INSTALL_MIRROR");
    }
    if (pypy_override) {
        m.pypy = std::move(pypy_override);
    } else {
        m.pypy = env_nonempty("UV_PYPY_INSTALL_MIRROR");
        if (!m.pypy) m.pypy = env_nonempty("YV_PYPY_INSTALL_MIRROR");
    }
    if (graalpy_override) {
        m.graalpy = std::move(graalpy_override);
    } else {
        m.graalpy = env_nonempty("UV_GRAALPY_INSTALL_MIRROR");
    }
    m.astral_base = env_nonempty("UV_ASTRAL_MIRROR_URL");
    if (!m.astral_base) m.astral_base = env_nonempty("ASTRAL_MIRROR_BASE_URL");
    return m;
}

std::string PythonInstallMirror::build_pbs_url(
    std::string_view tag, std::string_view filename) const {
    std::string encoded = url_encode_filename(filename);
    if (cpython) {
        return trim_trailing_slashes(*cpython) + "/" + std::string(tag) + "/" + encoded;
    }
    std::string base = astral_base.value_or(kDefaultAstralMirror);
    return trim_trailing_slashes(base) + kCpythonMirrorSuffix +
           std::string(tag) + "/" + encoded;
}

std::string PythonInstallMirror::build_pypy_url(std::string_view filename) const {
    std::string base = pypy.value_or("https://downloads.python.org/pypy");
    return trim_trailing_slashes(base) + "/" + std::string(filename);
}

std::string PythonInstallMirror::build_graalpy_url(
    std::string_view tag, std::string_view filename) const {
    std::string base = graalpy.value_or("https://github.com/oracle/graalpython/releases/download");
    return trim_trailing_slashes(base) + "/" + std::string(tag) + "/" + std::string(filename);
}

// ============================================================================
// Вспомогательные функции
// ============================================================================

std::string default_pbs_release_tag() {
    if (auto tag = env_nonempty("UV_PYTHON_DOWNLOADS_RELEASE_TAG")) {
        return *tag;
    }
    if (auto tag = env_nonempty("YV_PYTHON_DOWNLOADS_RELEASE_TAG")) {
        return *tag;
    }
    // Тег релиза python-build-standalone по умолчанию для uv 0.14.0
    return "20250317";
}

std::string pbs_archive_filename(const PythonInstallationKey& key, std::string_view release_tag) {
    // Формат: cpython-3.12.8+20250317-x86_64-unknown-linux-gnu-install_only.tar.gz
    // Для debug/freethreaded: cpython-3.13.1+freethreaded-20250317-...
    std::ostringstream oss;
    oss << key.implementation.long_name() << "-"
        << static_cast<int>(key.major) << "."
        << static_cast<int>(key.minor) << "."
        << static_cast<int>(key.patch);
    if (key.prerelease) {
        oss << key.prerelease->to_string();
    }
    if (key.variant == PythonVariant::Freethreaded) {
        oss << "+freethreaded";
    } else if (key.variant == PythonVariant::Debug) {
        oss << "+debug";
    }
    oss << "-" << release_tag << "-" << pbs_platform_triple(key.platform)
        << "-install_only.tar.gz";
    return oss.str();
}

std::variant<std::monostate, ManagedPythonError> download_url_to_file(
    const std::string& url,
    const std::filesystem::path& dest_file,
    int timeout_secs) {
    std::error_code ec;
    if (dest_file.has_parent_path()) {
        std::filesystem::create_directories(dest_file.parent_path(), ec);
    }

    FILE* fp = std::fopen(dest_file.string().c_str(), "wb");
    if (!fp) {
        return ManagedPythonError(
            ManagedPythonError::Kind::Io,
            "Failed to open destination file for download: " + dest_file.string());
    }

    CURL* curl = curl_easy_init();
    if (!curl) {
        std::fclose(fp);
        std::filesystem::remove(dest_file, ec);
        return ManagedPythonError(
            ManagedPythonError::Kind::Download,
            "Failed to initialize libcurl");
    }

    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_write_file_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, fp);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_FAILONERROR, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 30L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, static_cast<long>(timeout_secs));
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "uv/0.14.0");

    CURLcode rc = curl_easy_perform(curl);
    curl_easy_cleanup(curl);
    std::fclose(fp);

    if (rc != CURLE_OK) {
        std::filesystem::remove(dest_file, ec);
        return ManagedPythonError(
            ManagedPythonError::Kind::Download,
            "Failed to download `" + url + "`: " + curl_easy_strerror(rc));
    }
    return std::monostate{};
}

std::string sha256_file_hex(const std::filesystem::path& file) {
    return yv::extract::sha256_file_hex(file);
}

// ============================================================================
// ManagedPythonDownload
// ============================================================================

namespace {

// Построить экземпляр ManagedPythonDownload для полностью заданного ключа и зеркал
ManagedPythonDownload build_download_for_key(
    const PythonInstallationKey& key,
    const PythonInstallMirror& mirror) {
    ManagedPythonDownload dl;
    dl.key = key;

    ImplementationName known_impl = key.implementation.is_known()
        ? key.implementation.known_value()
        : ImplementationName::CPython;

    if (known_impl == ImplementationName::CPython) {
        dl.release_tag = default_pbs_release_tag();
        dl.archive_filename = pbs_archive_filename(key, dl.release_tag);
        std::string canonical = std::string(kCpythonDownloadsUrlPrefix) +
                                dl.release_tag + "/" + dl.archive_filename;

        if (mirror.cpython) {
            // Пользовательское зеркало: только один URL, без fallback (паритет с upstream)
            std::string base = trim_trailing_slashes(*mirror.cpython);
            dl.urls.push_back(base + "/" + dl.release_tag + "/" + dl.archive_filename);
        } else {
            // Дефолтное или кастомное Astral-зеркало + fallback на канонический GitHub
            std::string astral_base = mirror.astral_base.value_or(kDefaultAstralMirror);
            std::string mirror_url = trim_trailing_slashes(astral_base) +
                                     kCpythonMirrorSuffix +
                                     dl.release_tag + "/" + dl.archive_filename;
            dl.urls.push_back(mirror_url);
            if (!mirror.astral_base) {
                dl.urls.push_back(canonical);
            }
        }
    } else if (known_impl == ImplementationName::PyPy) {
        // Формат pypy: pypy3.{minor}-v{tag}-{triple}.tar.bz2
        std::string triple = key.platform.as_cargo_dist_triple();
        std::string ver = std::to_string(key.minor);
        dl.release_tag = "7.3.18";
        dl.archive_filename = "pypy3." + ver + "-v" + dl.release_tag + "-" + triple + ".tar.bz2";
        std::string canonical = std::string(kPypyDownloadsUrlPrefix) + dl.archive_filename;
        if (mirror.pypy) {
            dl.urls.push_back(trim_trailing_slashes(*mirror.pypy) + "/" + dl.archive_filename);
        } else {
            dl.urls.push_back(canonical);
        }
    } else if (known_impl == ImplementationName::GraalPy) {
        std::string triple = key.platform.as_cargo_dist_triple();
        dl.release_tag = "24.1.2";
        dl.archive_filename = "graalpy-community-" + std::to_string(key.major) + "." +
                              std::to_string(key.minor) + "." + std::to_string(key.patch) +
                              "-" + triple + ".tar.gz";
        std::string canonical = std::string(kGraalpyDownloadsUrlPrefix) +
                                dl.release_tag + "/" + dl.archive_filename;
        if (mirror.graalpy) {
            dl.urls.push_back(trim_trailing_slashes(*mirror.graalpy) + "/" +
                              dl.release_tag + "/" + dl.archive_filename);
        } else {
            dl.urls.push_back(canonical);
        }
    } else {
        dl.archive_filename = key.to_string() + ".tar.gz";
        dl.urls.push_back("https://github.com/astral-sh/python-build-standalone/releases/download/" +
                          dl.release_tag + "/" + dl.archive_filename);
    }

    return dl;
}

} // namespace

std::variant<ManagedPythonDownload, ManagedPythonError> ManagedPythonDownload::from_key(
    const PythonInstallationKey& key,
    PythonInstallMirror mirror) {
    // Если зеркала не переданы явно, подгрузим переменные окружения
    if (!mirror.cpython && !mirror.pypy && !mirror.graalpy && !mirror.astral_base) {
        mirror = PythonInstallMirror::from_env();
    }
    return build_download_for_key(key, mirror);
}

std::variant<ManagedPythonDownload, ManagedPythonError> ManagedPythonDownload::from_request(
    const PythonDownloadRequest& request,
    PythonInstallMirror mirror) {
    // Заполнить значения по умолчанию (CPython, платформа, build)
    auto filled_res = request.fill();
    if (std::holds_alternative<PythonDownloadRequestError>(filled_res)) {
        return ManagedPythonError(
            ManagedPythonError::Kind::UnsupportedPlatform,
            std::get<PythonDownloadRequestError>(filled_res).what());
    }
    PythonDownloadRequest filled = std::get<PythonDownloadRequest>(filled_res);

    auto plat_res = resolve_platform(filled);
    if (std::holds_alternative<ManagedPythonError>(plat_res)) {
        return std::get<ManagedPythonError>(plat_res);
    }
    platform::Platform plat = std::get<platform::Platform>(plat_res);

    ImplementationName impl = filled.implementation.value_or(ImplementationName::CPython);
    uint8_t major = 3;
    uint8_t minor = 12;
    uint8_t patch = 0;
    std::optional<yv::Prerelease> pre;
    PythonVariant variant = PythonVariant::Default;

    if (filled.version) {
        if (auto maj = filled.version->get_major()) major = *maj;
        if (auto min = filled.version->get_minor()) minor = *min;
        if (auto pat = filled.version->get_patch()) patch = *pat;
        pre = filled.version->get_prerelease();
        if (auto var = filled.version->get_variant()) variant = *var;
    }

    // Нормализовать variant для свободных потоков (Python 3.15+ по умолчанию)
    PythonVersion py_ver = PythonVersion::from_components(major, minor, patch, pre);
    if (variant == PythonVariant::Default && py_ver.is_free_threaded_default()) {
        variant = PythonVariant::Freethreaded;
    }

    PythonInstallationKey key(
        LenientImplementationName::known(impl),
        major, minor, patch, pre, plat, variant);

    if (!mirror.cpython && !mirror.pypy && !mirror.graalpy && !mirror.astral_base) {
        mirror = PythonInstallMirror::from_env();
    }
    return build_download_for_key(key, mirror);
}

std::variant<std::filesystem::path, ManagedPythonError> ManagedPythonDownload::download_to(
    const std::filesystem::path& download_dir,
    const std::filesystem::path& /*cache_dir*/) const {
    if (urls.empty()) {
        return ManagedPythonError(
            ManagedPythonError::Kind::Download,
            "No download URL available for `" + key.to_string() + "`");
    }

    std::error_code ec;
    std::filesystem::create_directories(download_dir, ec);
    auto dest = download_dir / archive_filename;

    // Если файл уже скачан и валиден — переиспользуем
    if (std::filesystem::is_regular_file(dest, ec) && !ec) {
        if (!sha256 || sha256_file_hex(dest) == *sha256) {
            return dest;
        }
    }

    std::string last_err;
    for (const auto& url : urls) {
        auto res = download_url_to_file(url, dest);
        if (std::holds_alternative<std::monostate>(res)) {
            if (sha256) {
                auto actual = sha256_file_hex(dest);
                if (actual != *sha256) {
                    last_err = "SHA-256 mismatch for `" + url + "`: expected " +
                               *sha256 + ", got " + actual;
                    std::filesystem::remove(dest, ec);
                    continue;
                }
            }
            return dest;
        }
        last_err = std::get<ManagedPythonError>(res).what();
    }

    return ManagedPythonError(
        ManagedPythonError::Kind::Download,
        "Failed to download `" + key.to_string() + "`: " + last_err);
}

std::variant<ManagedPythonInstallation, ManagedPythonError>
ManagedPythonDownload::extract_and_install(
    const std::filesystem::path& archive_path,
    const std::filesystem::path& python_install_dir,
    const std::filesystem::path& /*cache_dir*/) const {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(archive_path, ec) || ec) {
        return ManagedPythonError(
            ManagedPythonError::Kind::NotFound,
            "Archive file not found: " + archive_path.string());
    }

    // Создать временный каталог распаковки рядом с целевым
    auto staging_dir = python_install_dir / (key.to_string() + ".tmp");
    std::filesystem::remove_all(staging_dir, ec);
    std::filesystem::create_directories(staging_dir, ec);
    if (ec) {
        return ManagedPythonError(
            ManagedPythonError::Kind::Io,
            "Failed to create staging directory `" + staging_dir.string() + "`: " + ec.message());
    }

    // Распаковать архив через yv::extract
    auto fmt = yv::extract::detect_format(archive_path);
    if (!fmt) {
        std::filesystem::remove_all(staging_dir, ec);
        return ManagedPythonError(
            ManagedPythonError::Kind::Extract,
            "Unable to detect archive format for `" + archive_path.string() + "`");
    }

    yv::extract::ExtractOptions opts;
    opts.preserve_permissions = true;
    opts.validate_paths = true;

    try {
        (void)yv::extract::extract_archive_with_options(archive_path, staging_dir, *fmt, opts);
    } catch (const std::exception& e) {
        std::filesystem::remove_all(staging_dir, ec);
        return ManagedPythonError(
            ManagedPythonError::Kind::Extract,
            "Failed to extract `" + archive_path.string() + "`: " + e.what());
    }

    // Архивированный python-build-standalone содержит верхнеуровневый каталог "python/"
    auto content_root = staging_dir;
    if (std::filesystem::is_directory(staging_dir / "python", ec) && !ec) {
        content_root = staging_dir / "python";
    } else {
        // Ищем единственный верхнеуровневый каталог
        auto stripped = yv::extract::strip_component(staging_dir);
        if (std::filesystem::is_directory(stripped, ec) && !ec) {
            content_root = stripped;
        }
    }

    // Целевой каталог установки: <python_install_dir>/<key>/
    auto target_dir = python_install_dir / key.to_string();
    std::filesystem::create_directories(python_install_dir, ec);

    // Блокировка установки через .lock
    std::filesystem::create_directories(target_dir, ec);
    auto lock = yv::fs_util::LockedFile::acquire_no_wait(
        target_dir / kInstallationLockFile,
        yv::fs_util::LockedFileMode::Exclusive,
        "managed-python-install");

    // Переместить содержимое content_root в target_dir
    std::filesystem::remove_all(target_dir / "bin", ec);
    std::filesystem::remove_all(target_dir / "lib", ec);
    std::filesystem::remove_all(target_dir / "lib64", ec);
    std::filesystem::remove_all(target_dir / "share", ec);
    std::filesystem::remove_all(target_dir / "include", ec);

    for (const auto& entry : std::filesystem::directory_iterator(content_root, ec)) {
        if (ec) break;
        auto dest = target_dir / entry.path().filename();
        std::filesystem::remove_all(dest, ec);
        ec.clear();
        std::filesystem::rename(entry.path(), dest, ec);
        if (ec) {
            ec.clear();
            std::filesystem::copy(
                entry.path(), dest,
                std::filesystem::copy_options::recursive |
                    std::filesystem::copy_options::copy_symlinks |
                    std::filesystem::copy_options::overwrite_existing,
                ec);
        }
    }

    std::filesystem::remove_all(staging_dir, ec);

    // Убедиться в наличии симлинка bin/python (PEP 394) на Unix
    ManagedPythonInstallation inst(key, target_dir);
#if !defined(_WIN32)
    auto minor_exe = inst.executable_minor();
    auto default_exe = inst.executable_default();
    if (std::filesystem::exists(minor_exe, ec) && !ec &&
        !std::filesystem::exists(default_exe, ec)) {
        std::filesystem::create_symlink(minor_exe.filename(), default_exe, ec);
    }
#endif
    inst.ensure_executable();
    inst.mark_complete();

    if (!inst.is_valid()) {
        return ManagedPythonError(
            ManagedPythonError::Kind::InvalidInstallation,
            "Installed Python at `" + target_dir.string() + "` failed validation");
    }
    return inst;
}

std::variant<ManagedPythonInstallation, ManagedPythonError>
ManagedPythonDownload::download_and_install(
    const std::filesystem::path& python_install_dir,
    const std::filesystem::path& cache_dir) const {
    auto dl_dir = cache_dir.empty()
        ? (python_install_dir / ".downloads")
        : (cache_dir / "python-downloads");
    auto downloaded = download_to(dl_dir, cache_dir);
    if (std::holds_alternative<ManagedPythonError>(downloaded)) {
        return std::get<ManagedPythonError>(downloaded);
    }
    return extract_and_install(std::get<std::filesystem::path>(downloaded),
                               python_install_dir, cache_dir);
}

} // namespace yv::python
