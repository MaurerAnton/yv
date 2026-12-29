// Реализация DistributionFile, формирования multipart-формы и check-url (порт uv-publish).
#include "yv/publish.hpp"

#include "yv/distribution_filename.hpp"
#include "yv/extract.hpp"
#include "yv/fs.hpp"
#include "yv/metadata.hpp"
#include "yv/normalize.hpp"
#include "yv/pypi_types.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace yv::publish {
namespace {

/// Прочитать файл целиком в буфер.
std::string read_file_bytes(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw PublishError(PublishError::Kind::IoError,
                           "Failed to open file `" + path.string() + "`");
    }
    in.seekg(0, std::ios::end);
    auto sz = in.tellg();
    if (sz < 0) {
        throw PublishError(PublishError::Kind::IoError,
                           "Failed to determine size of `" + path.string() + "`");
    }
    in.seekg(0, std::ios::beg);
    std::string buf(static_cast<std::size_t>(sz), '\0');
    if (sz > 0) {
        in.read(buf.data(), sz);
    }
    return buf;
}

/// Вычислить hex-хеш для алгоритма через yv::extract::Hasher (потоковый).
std::string compute_hex_with_extract(yv::extract::HashAlgorithm algo, std::string_view bytes) {
    yv::extract::Hasher h(algo);
    h.update(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size());
    return h.finalize_hex();
}

/// Вычислить yv::pypi::HashDigest по байтам через OpenSSL EVP (в yv::pypi::HashDigest).
yv::pypi::HashDigest compute_digest(yv::pypi::HashAlgorithm algo, std::string_view bytes) {
    auto raw = yv::pypi::HashDigest::compute_bytes(
        algo, std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size()));
    return yv::pypi::HashDigest::from_bytes(algo, raw);
}

/// Экранировать имя файла/значение для заголовка Content-Disposition.
std::string escape_multipart_quote(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        if (c == '"' || c == '\\') out.push_back('\\');
        out.push_back(c);
    }
    return out;
}

/// Преобразовать строку в нижний регистр.
std::string to_lower(std::string_view s) {
    std::string out(s);
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

} // namespace

DistributionFile DistributionFile::from_path(const std::filesystem::path& path) {
    DistributionFile dist;
    dist.path = path;
    dist.raw_filename = path.filename().string();

    // Определяем тип файла по расширению.
    auto ext_res = yv::filename::DistExtension::from_path(path);
    if (std::holds_alternative<yv::filename::DistExtension>(ext_res)) {
        const auto& ext = std::get<yv::filename::DistExtension>(ext_res);
        if (ext.kind == yv::filename::DistExtension::Kind::Wheel) {
            dist.kind = DistributionKind::Wheel;
            auto parsed = yv::filename::WheelFilename::parse(dist.raw_filename);
            if (std::holds_alternative<yv::filename::WheelFilenameError>(parsed)) {
                throw PublishError(PublishError::Kind::InvalidFilename,
                                   "Invalid wheel filename `" + dist.raw_filename + "`: " +
                                       std::get<yv::filename::WheelFilenameError>(parsed).what());
            }
            const auto& wf = std::get<yv::filename::WheelFilename>(parsed);
            dist.package_name = wf.name.as_str();
            dist.package_version = wf.version.to_string();
        } else {
            dist.kind = DistributionKind::SourceDist;
            auto parsed = yv::filename::SourceDistFilename::parse_normalized_filename(dist.raw_filename);
            if (std::holds_alternative<yv::filename::SourceDistFilenameError>(parsed)) {
                throw PublishError(PublishError::Kind::InvalidFilename,
                                   "Invalid source distribution filename `" + dist.raw_filename +
                                       "`: " +
                                       std::get<yv::filename::SourceDistFilenameError>(parsed).what());
            }
            const auto& sf = std::get<yv::filename::SourceDistFilename>(parsed);
            if (sf.extension != yv::filename::SourceDistExtension::TarGz) {
                throw PublishError(
                    PublishError::Kind::InvalidFilename,
                    "Only files ending in `.tar.gz` are valid source distributions: `" +
                        dist.raw_filename + "`");
            }
            dist.package_name = sf.name.as_str();
            dist.package_version = sf.version.to_string();
        }
    } else {
        throw PublishError(PublishError::Kind::InvalidFilename,
                           "File is neither a wheel nor a source distribution: `" +
                               path.string() + "`");
    }

    std::string bytes = read_file_bytes(path);
    dist.size = bytes.size();

    // Вычисляем MD5, SHA-256 и BLAKE2b-256 через yv::pypi::HashDigest.
    dist.md5 = compute_digest(yv::pypi::HashAlgorithm::Md5, bytes);
    dist.sha256 = compute_digest(yv::pypi::HashAlgorithm::Sha256, bytes);
    dist.blake2b = compute_digest(yv::pypi::HashAlgorithm::Blake2b256, bytes);

    return dist;
}

std::vector<std::pair<std::string, std::string>> build_upload_form_fields(
    const DistributionFile& file,
    const std::optional<std::string>& attestations_json) {
    // Читаем метаданные дистрибутива через yv::metadata.
    std::ifstream in(file.path, std::ios::binary);
    std::ostringstream ss;
    ss << in.rdbuf();
    std::string bytes = ss.str();

    auto meta_res = yv::metadata::read_archive_metadata(file.raw_filename, bytes);
    if (std::holds_alternative<yv::metadata::MetadataError>(meta_res)) {
        throw PublishError(PublishError::Kind::PrepareFailed,
                           std::string("Failed to read metadata for `") + file.raw_filename +
                               "`: " + std::get<yv::metadata::MetadataError>(meta_res).what());
    }
    const auto& meta = std::get<yv::pypi::CoreMetadata>(meta_res);

    std::vector<std::pair<std::string, std::string>> fields;
    auto add = [&](std::string key, std::string val) {
        fields.emplace_back(std::move(key), std::move(val));
    };

    // Базовые поля Warehouse Upload API (протокол 1).
    add(":action", "file_upload");
    add("protocol_version", "1");
    add("metadata_version", meta.metadata_version.empty() ? "2.3" : meta.metadata_version);
    add("name", meta.name.empty() ? file.package_name : meta.name);
    add("version", meta.version.empty() ? file.package_version : meta.version);
    add("filetype", file.kind == DistributionKind::Wheel ? "bdist_wheel" : "sdist");

    if (file.kind == DistributionKind::Wheel) {
        auto wf_res = yv::filename::WheelFilename::parse(file.raw_filename);
        std::string pyver = "py3";
        if (std::holds_alternative<yv::filename::WheelFilename>(wf_res)) {
            const auto& wf = std::get<yv::filename::WheelFilename>(wf_res);
            std::ostringstream pv;
            for (std::size_t i = 0; i < wf.python_tags.size(); ++i) {
                if (i > 0) pv << '.';
                pv << wf.python_tags[i].to_string();
            }
            if (!wf.python_tags.empty()) pyver = pv.str();
        }
        add("pyversion", pyver);
    } else {
        add("pyversion", "source");
    }

    add("md5_digest", file.md5.digest());
    add("sha256_digest", file.sha256.digest());
    add("blake2_256_digest", file.blake2b.digest());

    auto add_if = [&](std::string_view key, const std::string& val) {
        if (!val.empty()) add(std::string(key), val);
    };
    add_if("summary", meta.summary);
    add_if("description_content_type", meta.description_content_type);
    add_if("description", meta.description);
    add_if("author", meta.author);
    add_if("author_email", meta.author_email);
    add_if("maintainer", meta.maintainer);
    add_if("maintainer_email", meta.maintainer_email);
    add_if("home_page", meta.home_page);
    add_if("keywords", meta.keywords);
    add_if("license", meta.license);
    add_if("license_expression", meta.license_expression);

    // GitLab PyPI и twine всегда передают requires_python (даже пустым).
    add("requires_python", meta.requires_python);

    for (const auto& c : meta.classifiers) add("classifiers", c);
    for (const auto& r : meta.requires_dist) add("requires_dist", r);
    for (const auto& e : meta.provides_extra) add("provides_extra", e);
    for (const auto& lf : meta.license_files) add("license_file", lf);
    for (const auto& p : meta.project_urls) {
        add("project_urls", p.first + ", " + p.second);
    }
    for (const auto& d : meta.dynamic) add("dynamic", d);
    for (const auto& pd : meta.provides_dist) add("provides_dist", pd);
    for (const auto& od : meta.obsoletes_dist) add("obsoletes_dist", od);

    if (attestations_json.has_value() && !attestations_json->empty()) {
        add("attestations", *attestations_json);
    }
    return fields;
}

std::string build_multipart_body(
    const std::string& boundary,
    const std::vector<std::pair<std::string, std::string>>& fields,
    const std::filesystem::path& content_path,
    const std::string& content_filename) {
    std::ostringstream body;

    auto write_field = [&](std::string_view name, std::string_view value) {
        body << "--" << boundary << "\r\n";
        body << "Content-Disposition: form-data; name=\"" << name << "\"\r\n\r\n";
        body << value << "\r\n";
    };

    for (const auto& [name, value] : fields) {
        write_field(name, value);
    }

    // Бинарное вложение `content`.
    std::string file_bytes = read_file_bytes(content_path);
    body << "--" << boundary << "\r\n";
    body << "Content-Disposition: form-data; name=\"content\"; filename=\""
         << escape_multipart_quote(content_filename) << "\"\r\n";
    body << "Content-Type: application/octet-stream\r\n\r\n";
    body.write(file_bytes.data(), static_cast<std::streamsize>(file_bytes.size()));
    body << "\r\n";

    body << "--" << boundary << "--\r\n";
    return body.str();
}

std::string extract_error_message(std::string_view body, int status_code) {
    if (body.empty()) {
        return "Server returned status code " + std::to_string(status_code);
    }
    // Пробуем разобрать JSON (PyPI Warehouse возвращает {"message": "...", "code": "..."}).
    try {
        auto j = nlohmann::json::parse(body);
        if (j.is_object()) {
            if (j.contains("message") && j["message"].is_string()) {
                return j["message"].get<std::string>();
            }
            if (j.contains("detail") && j["detail"].is_string()) {
                return j["detail"].get<std::string>();
            }
            if (j.contains("errors") && j["errors"].is_array() && !j["errors"].empty()) {
                return j["errors"][0].dump();
            }
        }
    } catch (...) {
    }
    // Иначе возвращаем усечённый plain text.
    std::string msg(body.substr(0, std::min<std::size_t>(body.size(), 512)));
    return msg;
}

} // namespace yv::publish
