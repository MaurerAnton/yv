// Реализация check_file_exists (PEP 503/691 check-url) для yv-publish.
#include "yv/publish.hpp"

#include "yv/auth.hpp"
#include "yv/pypi_types.hpp"

#include <algorithm>
#include <cctype>

namespace yv::publish {
namespace {

/// Преобразовать строку в нижний регистр.
std::string to_lower(std::string_view s) {
    std::string out(s);
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

/// Сравнить два имени файла дистрибутива с нормализацией разделителей колёсных имён.
bool dist_filename_matches(std::string_view candidate, std::string_view local_filename) {
    if (candidate == local_filename) return true;
    auto norm_dashes = [](std::string_view s) {
        std::string out(s);
        std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
            return (c == '_' || c == '-') ? '-' : static_cast<char>(std::tolower(c));
        });
        return out;
    };
    return norm_dashes(candidate) == norm_dashes(local_filename);
}

} // namespace

CheckExistingResult check_file_exists(const DistributionFile& file, std::string_view check_url) {
    CheckExistingResult res;
    std::string base(check_url);
    while (!base.empty() && base.back() == '/') base.pop_back();
    const std::string url = base + "/" + file.package_name + "/";

    std::map<std::string, std::string> headers;
    headers["Accept"] = "application/vnd.pypi.simple.v1+json, text/html;q=0.5";

    HttpResponse resp = http_request("GET", url, headers, {});
    if (!resp.ok()) {
        throw PublishError(PublishError::Kind::HttpError,
                           "Failed to query check URL `" + url + "`: " + resp.error);
    }
    if (resp.status_code == 404) {
        res.status = CheckExistingStatus::NotFound;
        return res;
    }
    if (!resp.is_success()) {
        throw PublishError(PublishError::Kind::HttpError,
                           "Check URL `" + url + "` returned HTTP " +
                               std::to_string(resp.status_code));
    }

    const auto ct = resp.header("content-type");
    bool is_json = (ct && ct->find("json") != std::string::npos) ||
                   (!resp.body.empty() && resp.body.front() == '{');

    std::optional<yv::pypi::Hashes> remote_hashes;
    if (is_json) {
        try {
            auto simple = yv::pypi::SimpleJson::parse(resp.body);
            for (const auto& f : simple.files) {
                if (dist_filename_matches(f.filename, file.raw_filename)) {
                    remote_hashes = f.hashes;
                    break;
                }
            }
        } catch (...) {
            // При ошибке разбора JSON считаем файл отсутствующим в индексе.
        }
    } else {
        // Разбор HTML-ссылок PEP 503: ищем имя файла и фрагмент #sha256=...
        std::size_t pos = 0;
        while ((pos = resp.body.find("href=\"", pos)) != std::string::npos) {
            pos += 6;
            std::size_t end = resp.body.find('"', pos);
            if (end == std::string::npos) break;
            std::string href = resp.body.substr(pos, end - pos);
            auto hash_pos = href.find('#');
            std::string url_part = hash_pos == std::string::npos ? href : href.substr(0, hash_pos);
            std::string frag = hash_pos == std::string::npos ? "" : href.substr(hash_pos + 1);
            auto slash = url_part.rfind('/');
            std::string fname = slash == std::string::npos ? url_part : url_part.substr(slash + 1);
            if (dist_filename_matches(fname, file.raw_filename)) {
                yv::pypi::Hashes hs;
                if (!frag.empty()) {
                    hs = yv::pypi::Hashes::parse_fragment(frag);
                }
                remote_hashes = hs;
                break;
            }
            pos = end;
        }
    }

    if (!remote_hashes.has_value()) {
        res.status = CheckExistingStatus::NotFound;
        return res;
    }

    // Предпочтение SHA-256 -> BLAKE2b -> MD5 (паритет с uv-publish).
    if (remote_hashes->sha256.has_value()) {
        res.remote_algorithm = yv::pypi::HashAlgorithm::Sha256;
        res.remote_hash = remote_hashes->sha256->str();
        res.local_hash = file.sha256.digest();
    } else if (remote_hashes->blake2b.has_value()) {
        res.remote_algorithm = yv::pypi::HashAlgorithm::Blake2b256;
        res.remote_hash = remote_hashes->blake2b->str();
        res.local_hash = file.blake2b.digest();
    } else if (remote_hashes->md5.has_value()) {
        res.remote_algorithm = yv::pypi::HashAlgorithm::Md5;
        res.remote_hash = remote_hashes->md5->str();
        res.local_hash = file.md5.digest();
    } else {
        res.status = CheckExistingStatus::MissingRemoteHash;
        res.message = "Hash is missing in index for `" + file.raw_filename + "`";
        return res;
    }

    if (to_lower(res.local_hash) == to_lower(res.remote_hash)) {
        res.status = CheckExistingStatus::IdenticalExists;
    } else {
        res.status = CheckExistingStatus::HashMismatch;
        res.message = "Local file and index file do not match for `" + file.raw_filename +
                      "`. Local: " + res.local_hash + ", Remote: " + res.remote_hash;
    }
    return res;
}

} // namespace yv::publish
