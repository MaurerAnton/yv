#include "yv/mock_pypi.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <map>
#include <mutex>
#include <optional>
#include <regex>
#include <sstream>
#include <stdexcept>
#include <utility>

#include <httplib.h>
#include <nlohmann/json.hpp>

#include "yv/test_util.hpp"

namespace yv::test_util {

// ============================================================
// Вспомогательные структуры и функции
// ============================================================

std::optional<std::string> MockRecordedRequest::header(std::string_view name) const {
    std::string key(name);
    std::transform(key.begin(), key.end(), key.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    const auto it = headers.find(key);
    if (it == headers.end()) {
        return std::nullopt;
    }
    return it->second;
}

std::optional<std::string> MockUploadCapture::field(std::string_view name) const {
    const auto it = fields.find(std::string(name));
    if (it == fields.end()) {
        return std::nullopt;
    }
    return it->second;
}

std::optional<std::string> MockUploadCapture::header(std::string_view name) const {
    std::string key(name);
    std::transform(key.begin(), key.end(), key.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    const auto it = headers.find(key);
    if (it == headers.end()) {
        return std::nullopt;
    }
    return it->second;
}

bool MockDistributionFile::is_sdist() const noexcept {
    auto ends_with = [](const std::string& s, std::string_view suffix) {
        return s.size() >= suffix.size() &&
               s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
    };
    return ends_with(filename, ".tar.gz") || ends_with(filename, ".zip") ||
           ends_with(filename, ".tar.bz2") || ends_with(filename, ".tar.xz");
}

std::string MockDistributionFile::sha256_hex() const {
    return test_util::sha256_hex(bytes);
}

std::string MockDistributionFile::metadata_sha256_hex() const {
    return test_util::sha256_hex(metadata_bytes);
}

namespace {

std::string to_lower(std::string_view s) {
    std::string out(s);
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

std::string trim(std::string_view s) {
    std::size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) {
        ++start;
    }
    std::size_t end = s.size();
    while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) {
        --end;
    }
    return std::string(s.substr(start, end - start));
}

std::string xml_escape(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            case '\'': out += "&#x27;"; break;
            default: out.push_back(c); break;
        }
    }
    return out;
}

std::vector<std::uint8_t> base64_decode(std::string_view input) {
    auto decode_char = [](unsigned char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '+') return 62;
        if (c == '/') return 63;
        return -1;
    };
    std::vector<std::uint8_t> out;
    out.reserve((input.size() * 3) / 4);
    std::uint32_t value = 0;
    int bits = -8;
    for (unsigned char c : input) {
        if (std::isspace(c) || c == '=') {
            continue;
        }
        const int d = decode_char(c);
        if (d < 0) {
            continue;
        }
        value = (value << 6) | static_cast<std::uint32_t>(d);
        bits += 6;
        if (bits >= 0) {
            out.push_back(static_cast<std::uint8_t>((value >> bits) & 0xFF));
            bits -= 8;
        }
    }
    return out;
}

std::string normalize_pkg_key(std::string_view name) {
    return normalize_pypi_path(name);
}

std::string default_wheel_filename(const std::string& pkg, const std::string& version) {
    return normalize_wheel_name(pkg) + "-" + version + "-py3-none-any.whl";
}

std::string default_sdist_filename(const std::string& pkg, const std::string& version) {
    return normalize_wheel_name(pkg) + "-" + version + ".tar.gz";
}

/// Разобрать multipart/form-data тело запроса Warehouse upload.
MockUploadCapture parse_multipart(const httplib::Request& req) {
    MockUploadCapture cap;
    cap.path = req.target;
    for (const auto& [k, v] : req.headers) {
        const std::string lk = to_lower(k);
        // При повторяющихся заголовках сохраняем первое значение (или объединяем Accept).
        if (const auto it = cap.headers.find(lk); it == cap.headers.end()) {
            cap.headers[lk] = v;
        } else if (lk == "accept") {
            it->second += ", " + v;
        }
    }
    cap.raw_body = req.body;

    const std::string content_type = req.get_header_value("Content-Type");
    std::string boundary;
    if (const auto bpos = content_type.find("boundary="); bpos != std::string::npos) {
        boundary = trim(content_type.substr(bpos + 9));
        if (!boundary.empty() && boundary.front() == '"' && boundary.back() == '"' &&
            boundary.size() >= 2) {
            boundary = boundary.substr(1, boundary.size() - 2);
        }
    }
    if (boundary.empty()) {
        // Возможно, тело - application/x-www-form-urlencoded.
        if (req.has_param(":action")) {
            cap.fields[":action"] = req.get_param_value(":action");
        }
        return cap;
    }

    const std::string delim = "--" + boundary;
    std::size_t pos = 0;
    while (pos < req.body.size()) {
        const std::size_t bpos = req.body.find(delim, pos);
        if (bpos == std::string::npos) {
            break;
        }
        std::size_t part_start = bpos + delim.size();
        if (part_start + 2 <= req.body.size() && req.body.compare(part_start, 2, "--") == 0) {
            break; // закрывающая граница
        }
        if (part_start + 2 <= req.body.size() && req.body.compare(part_start, 2, "\r\n") == 0) {
            part_start += 2;
        } else if (part_start < req.body.size() && req.body[part_start] == '\n') {
            part_start += 1;
        }

        const std::size_t next_delim = req.body.find(delim, part_start);
        if (next_delim == std::string::npos) {
            break;
        }
        std::size_t part_end = next_delim;
        if (part_end >= part_start + 2 && req.body.compare(part_end - 2, 2, "\r\n") == 0) {
            part_end -= 2;
        } else if (part_end > part_start && req.body[part_end - 1] == '\n') {
            part_end -= 1;
        }

        const std::string_view part(req.body.data() + part_start, part_end - part_start);
        const std::size_t header_end = part.find("\r\n\r\n");
        std::size_t sep_len = 4;
        if (header_end == std::string_view::npos) {
            if (part.find("\n\n") == std::string_view::npos) {
                pos = next_delim;
                continue;
            }
            sep_len = 2;
        }
        const std::size_t hdr_pos = (header_end != std::string_view::npos) ? header_end
                                                                           : part.find("\n\n");
        const std::string_view hdr_block = part.substr(0, hdr_pos);
        const std::string_view body_view = part.substr(hdr_pos + sep_len);

        std::string field_name;
        std::optional<std::string> filename;
        std::string part_content_type;

        std::istringstream hss(std::string(hdr_block));
        std::string line;
        while (std::getline(hss, line)) {
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            const std::string lline = to_lower(line);
            if (lline.rfind("content-disposition:", 0) == 0) {
                if (const auto np = line.find("name=\""); np != std::string::npos) {
                    const auto end_q = line.find('"', np + 6);
                    if (end_q != std::string::npos) {
                        field_name = line.substr(np + 6, end_q - (np + 6));
                    }
                }
                if (const auto fp = line.find("filename=\""); fp != std::string::npos) {
                    const auto end_q = line.find('"', fp + 10);
                    if (end_q != std::string::npos) {
                        filename = line.substr(fp + 10, end_q - (fp + 10));
                    }
                }
            } else if (lline.rfind("content-type:", 0) == 0) {
                part_content_type = trim(line.substr(13));
            }
        }

        if (!field_name.empty()) {
            if (filename.has_value()) {
                MockUploadedFile uf;
                uf.field_name = field_name;
                uf.filename = *filename;
                uf.content_type = part_content_type;
                uf.bytes.assign(body_view.begin(), body_view.end());
                cap.files[field_name] = std::move(uf);
            } else {
                const std::string val(body_view);
                cap.fields[field_name] = val;
                cap.multi_fields[field_name].push_back(val);
            }
        }
        pos = next_delim;
    }

    return cap;
}

} // namespace

// ============================================================
// Внутреннее состояние MockPyPIServer
// ============================================================

struct MockPyPIServer::State {
    mutable std::mutex mu;

    std::map<std::string, std::string> package_summaries;
    std::map<std::string, std::vector<MockDistributionFile>> packages;
    std::map<std::string, std::vector<std::uint8_t>> extra_files;

    // Авторизация
    std::optional<std::pair<std::string, std::string>> basic_auth;
    std::optional<std::string> bearer_auth;
    bool auth_simple{true};
    bool auth_files{true};
    bool auth_pypi_json{true};
    bool auth_upload{true};

    // Имитация сбоев
    struct FailurePlan {
        std::string pattern;
        std::vector<int> statuses; // очередь кодов ответов
        std::string body{"simulated transient error"};
    };
    std::vector<FailurePlan> failures;
    std::string retry_after;

    // Журналы
    std::vector<MockRecordedRequest> requests;
    std::vector<MockUploadCapture> uploads;

    static MockRecordedRequest make_record(const httplib::Request& req, const httplib::Response& res) {
        MockRecordedRequest rec;
        rec.method = req.method;
        rec.path = req.path;
        rec.target = req.target;
        for (const auto& [k, v] : req.headers) {
            const std::string lk = to_lower(k);
            auto it = rec.headers.find(lk);
            if (it == rec.headers.end()) {
                rec.headers[lk] = v;
            } else if (lk == "accept" || lk == "if-none-match") {
                it->second += ", " + v;
            }
        }
        rec.body = req.body;
        rec.response_status = res.status;
        rec.response_bytes = res.body.size();
        return rec;
    }

    void record(const httplib::Request& req, const httplib::Response& res) {
        std::lock_guard<std::mutex> lock(mu);
        requests.push_back(make_record(req, res));
    }

    /// Проверить Basic/Bearer авторизацию. Возвращает false, если нужен 401.
    bool check_auth(const httplib::Request& req, bool scope_enabled) const {
        if (!scope_enabled) {
            return true;
        }
        if (!basic_auth.has_value() && !bearer_auth.has_value()) {
            return true;
        }
        const std::string auth_hdr = req.get_header_value("Authorization");
        if (auth_hdr.empty()) {
            return false;
        }
        if (basic_auth.has_value()) {
            const std::string expected_prefix = "Basic " + base64url_encode_standard(
                basic_auth->first + ":" + basic_auth->second);
            if (auth_hdr == expected_prefix) {
                return true;
            }
            if (auth_hdr.rfind("Basic ", 0) == 0) {
                const auto decoded = base64_decode(auth_hdr.substr(6));
                const std::string decoded_str(decoded.begin(), decoded.end());
                if (decoded_str == (basic_auth->first + ":" + basic_auth->second)) {
                    return true;
                }
            }
        }
        if (bearer_auth.has_value()) {
            if (auth_hdr == ("Bearer " + *bearer_auth)) {
                return true;
            }
        }
        return false;
    }

    static std::string base64url_encode_standard(std::string_view input) {
        static constexpr char kAlphabet[] =
            "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        const auto* data = reinterpret_cast<const std::uint8_t*>(input.data());
        const std::size_t size = input.size();
        std::string out;
        out.reserve(((size + 2) / 3) * 4);
        std::size_t i = 0;
        while (i + 2 < size) {
            const std::uint32_t triple =
                (static_cast<std::uint32_t>(data[i]) << 16) |
                (static_cast<std::uint32_t>(data[i + 1]) << 8) |
                static_cast<std::uint32_t>(data[i + 2]);
            out.push_back(kAlphabet[(triple >> 18) & 0x3F]);
            out.push_back(kAlphabet[(triple >> 12) & 0x3F]);
            out.push_back(kAlphabet[(triple >> 6) & 0x3F]);
            out.push_back(kAlphabet[triple & 0x3F]);
            i += 3;
        }
        const std::size_t rem = size - i;
        if (rem == 1) {
            const std::uint32_t v = static_cast<std::uint32_t>(data[i]) << 16;
            out.push_back(kAlphabet[(v >> 18) & 0x3F]);
            out.push_back(kAlphabet[(v >> 12) & 0x3F]);
            out.push_back('=');
            out.push_back('=');
        } else if (rem == 2) {
            const std::uint32_t v = (static_cast<std::uint32_t>(data[i]) << 16) |
                                    (static_cast<std::uint32_t>(data[i + 1]) << 8);
            out.push_back(kAlphabet[(v >> 18) & 0x3F]);
            out.push_back(kAlphabet[(v >> 12) & 0x3F]);
            out.push_back(kAlphabet[(v >> 6) & 0x3F]);
            out.push_back('=');
        }
        return out;
    }

    /// Применить правило имитации временного сбоя (вызывается под mu).
    std::optional<int> consume_failure_locked(const std::string& path) {
        for (auto& plan : failures) {
            if (plan.statuses.empty()) {
                continue;
            }
            try {
                if (std::regex_match(path, std::regex(plan.pattern))) {
                    const int status = plan.statuses.front();
                    plan.statuses.erase(plan.statuses.begin());
                    return status;
                }
            } catch (const std::regex_error&) {
                if (plan.pattern == path) {
                    const int status = plan.statuses.front();
                    plan.statuses.erase(plan.statuses.begin());
                    return status;
                }
            }
        }
        return std::nullopt;
    }
};

// ============================================================
// MockPyPIServer
// ============================================================

MockPyPIServer::MockPyPIServer()
    : server_(std::make_unique<httplib::Server>()), state_(std::make_unique<State>()) {
    port_ = server_->bind_to_any_port("127.0.0.1");
    if (port_ <= 0) {
        throw std::runtime_error("MockPyPIServer: failed to bind ephemeral port on 127.0.0.1");
    }
    setup_routes();
    thread_ = std::thread([this]() { server_->listen_after_bind(); });
}

MockPyPIServer::~MockPyPIServer() {
    stop();
}

void MockPyPIServer::stop() {
    if (stopped_.exchange(true)) {
        return;
    }
    if (server_) {
        server_->stop();
    }
    if (thread_.joinable()) {
        thread_.join();
    }
}

std::string MockPyPIServer::url() const {
    return "http://127.0.0.1:" + std::to_string(port_);
}

std::string MockPyPIServer::simple_url(const std::string& pkg) const {
    return url() + "/simple/" + normalize_pkg_key(pkg) + "/";
}

std::string MockPyPIServer::file_url(const std::string& filename) const {
    return url() + "/files/" + filename;
}

std::string MockPyPIServer::pypi_json_url(const std::string& pkg, const std::string& version) const {
    if (version.empty()) {
        return url() + "/pypi/" + normalize_pkg_key(pkg) + "/json";
    }
    return url() + "/pypi/" + normalize_pkg_key(pkg) + "/" + version + "/json";
}

void MockPyPIServer::add_package(const std::string& name, const std::string& summary) {
    std::lock_guard<std::mutex> lock(state_->mu);
    const std::string key = normalize_pkg_key(name);
    state_->package_summaries[key] = summary;
    state_->packages.try_emplace(key);
}

void MockPyPIServer::add_wheel(const std::string& pkg, const std::string& version,
                               const std::vector<std::uint8_t>& wheel_bytes,
                               std::optional<std::string> requires_python, bool yanked,
                               std::optional<std::vector<std::uint8_t>> metadata_bytes) {
    add_wheel_file(pkg, version, default_wheel_filename(pkg, version), wheel_bytes,
                   std::move(requires_python), yanked, "", std::move(metadata_bytes));
}

void MockPyPIServer::add_wheel_file(const std::string& pkg, const std::string& version,
                                    const std::string& filename,
                                    const std::vector<std::uint8_t>& wheel_bytes,
                                    std::optional<std::string> requires_python, bool yanked,
                                    std::string yanked_reason,
                                    std::optional<std::vector<std::uint8_t>> metadata_bytes) {
    std::lock_guard<std::mutex> lock(state_->mu);
    const std::string key = normalize_pkg_key(pkg);
    MockDistributionFile dist;
    dist.filename = filename;
    dist.package_name = key;
    dist.version = version;
    dist.bytes = wheel_bytes;
    dist.requires_python = std::move(requires_python);
    dist.yanked = yanked;
    dist.yanked_reason = std::move(yanked_reason);
    if (metadata_bytes.has_value()) {
        dist.has_metadata = true;
        dist.metadata_bytes = std::move(*metadata_bytes);
    }
    state_->packages[key].push_back(std::move(dist));
}

void MockPyPIServer::add_wheel(const WheelBuilder& builder,
                               std::optional<std::string> requires_python, bool yanked,
                               std::optional<std::vector<std::uint8_t>> metadata_bytes) {
    const auto wheel_bytes = builder.build();
    if (!metadata_bytes.has_value()) {
        const std::string md = builder.build_metadata();
        metadata_bytes = std::vector<std::uint8_t>(md.begin(), md.end());
    }
    auto effective_req_py = std::move(requires_python);
    if (!effective_req_py.has_value() && !builder.build_metadata().empty()) {
        // Извлекаем Requires-Python из METADATA, если не задано явно.
        const std::string md = builder.build_metadata();
        const std::string prefix = "Requires-Python:";
        const std::size_t pos = md.find(prefix);
        if (pos != std::string::npos) {
            const std::size_t start = pos + prefix.size();
            const std::size_t end = md.find('\n', start);
            effective_req_py = trim(md.substr(start, end == std::string::npos ? std::string::npos
                                                                              : end - start));
        }
    }
    add_wheel_file(builder.normalized_name(), builder.version(), builder.wheel_filename(),
                   wheel_bytes, std::move(effective_req_py), yanked, "",
                   std::move(metadata_bytes));
}

void MockPyPIServer::add_sdist(const std::string& pkg, const std::string& version,
                               const std::vector<std::uint8_t>& sdist_bytes,
                               std::optional<std::string> requires_python, bool yanked,
                               std::optional<std::vector<std::uint8_t>> metadata_bytes) {
    add_sdist_file(pkg, version, default_sdist_filename(pkg, version), sdist_bytes,
                   std::move(requires_python), yanked, "", std::move(metadata_bytes));
}

void MockPyPIServer::add_sdist_file(const std::string& pkg, const std::string& version,
                                    const std::string& filename,
                                    const std::vector<std::uint8_t>& sdist_bytes,
                                    std::optional<std::string> requires_python, bool yanked,
                                    std::string yanked_reason,
                                    std::optional<std::vector<std::uint8_t>> metadata_bytes) {
    std::lock_guard<std::mutex> lock(state_->mu);
    const std::string key = normalize_pkg_key(pkg);
    MockDistributionFile dist;
    dist.filename = filename;
    dist.package_name = key;
    dist.version = version;
    dist.bytes = sdist_bytes;
    dist.requires_python = std::move(requires_python);
    dist.yanked = yanked;
    dist.yanked_reason = std::move(yanked_reason);
    if (metadata_bytes.has_value()) {
        dist.has_metadata = true;
        dist.metadata_bytes = std::move(*metadata_bytes);
    }
    state_->packages[key].push_back(std::move(dist));
}

void MockPyPIServer::add_sdist(const SdistBuilder& builder,
                               std::optional<std::string> requires_python, bool yanked,
                               std::optional<std::vector<std::uint8_t>> metadata_bytes) {
    const auto sdist_bytes = builder.build();
    if (!metadata_bytes.has_value()) {
        const std::string pkg_info = builder.build_pkg_info();
        metadata_bytes = std::vector<std::uint8_t>(pkg_info.begin(), pkg_info.end());
    }
    add_sdist_file(builder.normalized_name(), builder.version(), builder.sdist_filename(),
                   sdist_bytes, std::move(requires_python), yanked, "",
                   std::move(metadata_bytes));
}

void MockPyPIServer::add_extra_file(const std::string& filename,
                                    const std::vector<std::uint8_t>& bytes) {
    std::lock_guard<std::mutex> lock(state_->mu);
    state_->extra_files[filename] = bytes;
}

void MockPyPIServer::set_yanked(const std::string& filename, bool yanked, const std::string& reason) {
    std::lock_guard<std::mutex> lock(state_->mu);
    for (auto& [_, dists] : state_->packages) {
        for (auto& dist : dists) {
            if (dist.filename == filename) {
                dist.yanked = yanked;
                dist.yanked_reason = reason;
            }
        }
    }
}

void MockPyPIServer::clear() {
    std::lock_guard<std::mutex> lock(state_->mu);
    state_->package_summaries.clear();
    state_->packages.clear();
    state_->extra_files.clear();
    state_->basic_auth.reset();
    state_->bearer_auth.reset();
    state_->auth_simple = true;
    state_->auth_files = true;
    state_->auth_pypi_json = true;
    state_->auth_upload = true;
    state_->failures.clear();
    state_->retry_after.clear();
    state_->requests.clear();
    state_->uploads.clear();
}

void MockPyPIServer::set_auth_basic(std::string username, std::string password) {
    std::lock_guard<std::mutex> lock(state_->mu);
    state_->basic_auth = std::make_pair(std::move(username), std::move(password));
}

void MockPyPIServer::set_auth_bearer(std::string token) {
    std::lock_guard<std::mutex> lock(state_->mu);
    state_->bearer_auth = std::move(token);
}

void MockPyPIServer::clear_auth() {
    std::lock_guard<std::mutex> lock(state_->mu);
    state_->basic_auth.reset();
    state_->bearer_auth.reset();
}

void MockPyPIServer::set_auth_scopes(bool simple, bool files, bool pypi_json, bool upload) {
    std::lock_guard<std::mutex> lock(state_->mu);
    state_->auth_simple = simple;
    state_->auth_files = files;
    state_->auth_pypi_json = pypi_json;
    state_->auth_upload = upload;
}

void MockPyPIServer::add_transient_failure(int status_code, int count, const std::string& pattern,
                                           std::string body) {
    std::lock_guard<std::mutex> lock(state_->mu);
    if (count <= 0) {
        return;
    }
    State::FailurePlan plan;
    plan.pattern = pattern;
    plan.statuses.assign(static_cast<std::size_t>(count), status_code);
    plan.body = std::move(body);
    state_->failures.push_back(std::move(plan));
}

void MockPyPIServer::set_failure_sequence(const std::vector<int>& statuses,
                                          const std::string& pattern) {
    std::lock_guard<std::mutex> lock(state_->mu);
    if (statuses.empty()) {
        return;
    }
    State::FailurePlan plan;
    plan.pattern = pattern;
    plan.statuses = statuses;
    plan.body = "simulated transient error";
    state_->failures.push_back(std::move(plan));
}

void MockPyPIServer::set_retry_after(std::string value) {
    std::lock_guard<std::mutex> lock(state_->mu);
    state_->retry_after = std::move(value);
}

std::vector<MockRecordedRequest> MockPyPIServer::requests() const {
    std::lock_guard<std::mutex> lock(state_->mu);
    return state_->requests;
}

void MockPyPIServer::clear_requests() {
    std::lock_guard<std::mutex> lock(state_->mu);
    state_->requests.clear();
}

std::size_t MockPyPIServer::request_count() const {
    std::lock_guard<std::mutex> lock(state_->mu);
    return state_->requests.size();
}

std::size_t MockPyPIServer::request_count(std::string_view method, std::string_view path_prefix) const {
    std::lock_guard<std::mutex> lock(state_->mu);
    std::size_t count = 0;
    for (const auto& r : state_->requests) {
        if (r.method == method && r.path.rfind(path_prefix, 0) == 0) {
            ++count;
        }
    }
    return count;
}

std::vector<MockUploadCapture> MockPyPIServer::uploads() const {
    std::lock_guard<std::mutex> lock(state_->mu);
    return state_->uploads;
}

void MockPyPIServer::clear_uploads() {
    std::lock_guard<std::mutex> lock(state_->mu);
    state_->uploads.clear();
}

// ============================================================
// Маршрутизация и обработчики HTTP
// ============================================================

void MockPyPIServer::setup_routes() {
    // Предварительный перехват: проверка авторизации и имитация сбоев.
    server_->set_pre_routing_handler([this](const httplib::Request& req, httplib::Response& res) {
        const std::string path = req.path;

        std::optional<int> failure_status;
        std::string retry_after;
        {
            std::lock_guard<std::mutex> lock(state_->mu);
            bool auth_scope = true;
            if (path.rfind("/simple", 0) == 0) {
                auth_scope = state_->auth_simple;
            } else if (path.rfind("/files/", 0) == 0) {
                auth_scope = state_->auth_files;
            } else if (path.rfind("/pypi/", 0) == 0) {
                auth_scope = state_->auth_pypi_json;
            } else if (path.rfind("/legacy", 0) == 0) {
                auth_scope = state_->auth_upload;
            }
            if (!state_->check_auth(req, auth_scope)) {
                res.status = 401;
                res.set_header("WWW-Authenticate",
                               state_->basic_auth.has_value() ? "Basic realm=\"mock-pypi\""
                                                              : "Bearer realm=\"mock-pypi\"");
                res.set_content("{\"error\": \"Unauthorized\"}", "application/json");
                state_->requests.push_back(State::make_record(req, res));
                return httplib::Server::HandlerResponse::Handled;
            }
            failure_status = state_->consume_failure_locked(path);
            retry_after = state_->retry_after;
        }

        if (failure_status.has_value()) {
            res.status = *failure_status;
            if (!retry_after.empty() &&
                (*failure_status == 429 || *failure_status == 503)) {
                res.set_header("Retry-After", retry_after);
            }
            res.set_content("{\"error\": \"Transient failure\"}", "application/json");
            state_->record(req, res);
            return httplib::Server::HandlerResponse::Handled;
        }

        return httplib::Server::HandlerResponse::Unhandled;
    });

    // --------------------------------------------------------
    // Заглушка 404 регистрируется ПЕРВОЙ, т.к. cpp-httplib проверяет
    // обработчики в обратном порядке регистрации (последний зарегистрированный — приоритетнее).
    // --------------------------------------------------------
    server_->Get(R"(.*)", [this](const httplib::Request& req, httplib::Response& res) {
        res.status = 404;
        res.set_content("Not Found", "text/plain");
        state_->record(req, res);
    });
    server_->Post(R"(.*)", [this](const httplib::Request& req, httplib::Response& res) {
        res.status = 404;
        res.set_content("Not Found", "text/plain");
        state_->record(req, res);
    });

    // --------------------------------------------------------
    // GET /simple/<pkg>/ и /simple/<pkg> (PEP 503 HTML + PEP 691 JSON)
    // --------------------------------------------------------
    auto handle_simple = [this](const httplib::Request& req, httplib::Response& res) {
        std::string pkg;
        if (req.matches.size() >= 2) {
            pkg = normalize_pkg_key(req.matches[1].str());
        } else {
            pkg = normalize_pkg_key(req.path.substr(std::string("/simple/").size()));
        }
        while (!pkg.empty() && pkg.back() == '/') {
            pkg.pop_back();
        }

        std::vector<MockDistributionFile> dists;
        bool found = false;
        {
            std::lock_guard<std::mutex> lock(state_->mu);
            if (const auto it = state_->packages.find(pkg); it != state_->packages.end()) {
                found = true;
                dists = it->second;
            }
        }
        if (!found) {
            res.status = 404;
            res.set_content("Not Found", "text/plain");
            state_->record(req, res);
            return;
        }

        // Детерминированный порядок файлов по имени.
        std::sort(dists.begin(), dists.end(),
                  [](const MockDistributionFile& a, const MockDistributionFile& b) {
                      return a.filename < b.filename;
                  });

        const std::string accept = to_lower(req.get_header_value("Accept"));
        const bool want_json =
            accept.find("application/vnd.pypi.simple.v1+json") != std::string::npos;

        std::string body;
        std::string content_type;
        if (want_json) {
            content_type = "application/vnd.pypi.simple.v1+json";
            nlohmann::json root;
            root["meta"] = {{"api-version", "1.1"}};
            root["name"] = pkg;
            root["versions"] = nlohmann::json::array();
            root["files"] = nlohmann::json::array();

            std::vector<std::string> versions_seen;
            for (const auto& d : dists) {
                nlohmann::json fj;
                fj["filename"] = d.filename;
                fj["url"] = "/files/" + d.filename;
                fj["hashes"] = {{"sha256", d.sha256_hex()}};
                if (d.requires_python.has_value()) {
                    fj["requires-python"] = *d.requires_python;
                }
                if (d.has_metadata) {
                    fj["dist-info-metadata"] = {{"sha256", d.metadata_sha256_hex()}};
                    fj["core-metadata"] = {{"sha256", d.metadata_sha256_hex()}};
                } else {
                    fj["dist-info-metadata"] = false;
                    fj["core-metadata"] = false;
                }
                fj["yanked"] = d.yanked ? nlohmann::json(d.yanked_reason) : nlohmann::json(false);
                fj["size"] = d.bytes.size();
                root["files"].push_back(std::move(fj));
                if (std::find(versions_seen.begin(), versions_seen.end(), d.version) ==
                    versions_seen.end()) {
                    versions_seen.push_back(d.version);
                }
            }
            root["versions"] = versions_seen;
            body = root.dump();
        } else {
            content_type = "text/html; charset=utf-8";
            std::ostringstream html;
            html << "<!DOCTYPE html>\n";
            html << "<html>\n  <head>\n    <meta name=\"pypi:repository-version\" "
                    "content=\"1.1\">\n    <title>Links for "
                 << xml_escape(pkg) << "</title>\n  </head>\n  <body>\n    <h1>Links for "
                 << xml_escape(pkg) << "</h1>\n";
            for (const auto& d : dists) {
                html << "    <a href=\"/files/" << xml_escape(d.filename)
                     << "#sha256=" << d.sha256_hex() << "\"";
                if (d.requires_python.has_value()) {
                    html << " data-requires-python=\"" << xml_escape(*d.requires_python) << "\"";
                }
                if (d.has_metadata) {
                    const std::string md_hash = d.metadata_sha256_hex();
                    html << " data-dist-info-metadata=\"sha256=" << md_hash << "\"";
                    html << " data-core-metadata=\"sha256=" << md_hash << "\"";
                }
                if (d.yanked) {
                    html << " data-yanked=\"" << xml_escape(d.yanked_reason) << "\"";
                }
                html << ">" << xml_escape(d.filename) << "</a><br>\n";
            }
            html << "  </body>\n</html>\n";
            body = html.str();
        }

        const std::string etag = state_->base64url_encode_standard(
            sha256_hex(body).substr(0, 24));
        const std::string quoted_etag = "\"" + etag + "\"";
        const std::string if_none_match = req.get_header_value("If-None-Match");

        res.set_header("ETag", quoted_etag);
        res.set_header("Cache-Control", "no-cache");
        if (!if_none_match.empty() &&
            (if_none_match == quoted_etag || if_none_match == "*" ||
             if_none_match.find(etag) != std::string::npos)) {
            res.status = 304;
            res.body.clear();
            state_->record(req, res);
            return;
        }

        res.status = 200;
        res.set_content(body, content_type);
        state_->record(req, res);
    };

    server_->Get(R"(/simple/([^/]+)/?)", handle_simple);

    // --------------------------------------------------------
    // GET /files/<filename> и /files/<filename>.metadata (Range + ETag + 304)
    // --------------------------------------------------------
    auto handle_files_impl = [this](const httplib::Request& req, httplib::Response& res,
                                    const std::string& filename) {
        bool is_metadata_sidecar = false;
        const std::string kMetaSuffix = ".metadata";

        std::vector<std::uint8_t> payload;
        std::string content_type = "application/octet-stream";
        bool found = false;

        {
            std::lock_guard<std::mutex> lock(state_->mu);
            auto lookup = [&](const std::string& fname) -> std::optional<MockDistributionFile> {
                for (const auto& [_, dists] : state_->packages) {
                    for (const auto& d : dists) {
                        if (d.filename == fname) {
                            return d;
                        }
                    }
                }
                return std::nullopt;
            };

            if (filename.size() > kMetaSuffix.size() &&
                filename.compare(filename.size() - kMetaSuffix.size(), kMetaSuffix.size(),
                                 kMetaSuffix) == 0) {
                const std::string base_name =
                    filename.substr(0, filename.size() - kMetaSuffix.size());
                if (auto dist = lookup(base_name); dist.has_value() && dist->has_metadata) {
                    found = true;
                    is_metadata_sidecar = true;
                    payload = dist->metadata_bytes;
                    content_type = "text/x-python-metadata; charset=utf-8";
                }
            }
            if (!found) {
                if (auto dist = lookup(filename); dist.has_value()) {
                    found = true;
                    payload = dist->bytes;
                    content_type = dist->is_sdist()
                                       ? "application/gzip"
                                       : "application/octet-stream";
                } else if (const auto it = state_->extra_files.find(filename);
                           it != state_->extra_files.end()) {
                    found = true;
                    payload = it->second;
                }
            }
        }

        if (!found) {
            res.status = 404;
            res.set_content("File Not Found", "text/plain");
            state_->record(req, res);
            return;
        }

        const std::string etag = "\"" + sha256_hex(payload) + "\"";
        res.set_header("ETag", etag);
        res.set_header("Accept-Ranges", "bytes");

        const std::string if_none_match = req.get_header_value("If-None-Match");
        if (!if_none_match.empty() &&
            (if_none_match == etag || if_none_match == "*" ||
             if_none_match.find(etag) != std::string::npos)) {
            res.status = 304;
            res.body.clear();
            state_->record(req, res);
            return;
        }

        const std::string range_hdr = req.get_header_value("Range");
        if (!range_hdr.empty()) {
            // Поддерживаем формат: bytes=start-end | bytes=start- | bytes=-suffix
            const std::size_t eq = range_hdr.find('=');
            const std::string spec = (eq == std::string::npos) ? range_hdr : range_hdr.substr(eq + 1);
            const std::size_t dash = spec.find('-');
            const std::size_t total = payload.size();

            auto parse_size = [](const std::string& s) -> std::optional<std::size_t> {
                if (s.empty()) {
                    return std::nullopt;
                }
                std::size_t val = 0;
                for (char c : s) {
                    if (!std::isdigit(static_cast<unsigned char>(c))) {
                        return std::nullopt;
                    }
                    val = val * 10 + static_cast<std::size_t>(c - '0');
                }
                return val;
            };

            bool valid_range = false;
            std::size_t start = 0;
            std::size_t end = 0;
            if (dash != std::string::npos && total > 0) {
                const std::string left = trim(spec.substr(0, dash));
                const std::string right = trim(spec.substr(dash + 1));
                if (left.empty() && !right.empty()) {
                    // Суффиксный диапазон: последние N байт.
                    if (auto suffix = parse_size(right); suffix.has_value() && *suffix > 0) {
                        const std::size_t len = std::min(*suffix, total);
                        start = total - len;
                        end = total - 1;
                        valid_range = true;
                    }
                } else if (!left.empty()) {
                    if (auto s = parse_size(left); s.has_value() && *s < total) {
                        start = *s;
                        if (right.empty()) {
                            end = total - 1;
                        } else if (auto e = parse_size(right); e.has_value()) {
                            if (*e >= start) {
                                end = std::min(*e, total - 1);
                            }
                        }
                        if (end >= start) {
                            valid_range = true;
                        }
                    }
                }
            }

            if (!valid_range) {
                res.status = 416;
                res.set_header("Content-Range", "bytes */" + std::to_string(total));
                res.set_content("Range Not Satisfiable", "text/plain");
                state_->record(req, res);
                return;
            }

            const std::size_t slice_len = end - start + 1;
            res.status = 206;
            res.set_header("Content-Range",
                           "bytes " + std::to_string(start) + "-" + std::to_string(end) + "/" +
                               std::to_string(total));
            res.set_header("Content-Length", std::to_string(slice_len));
            res.set_header("Content-Type", content_type);
            if (slice_len > 0) {
                res.body.assign(reinterpret_cast<const char*>(payload.data() + start), slice_len);
            }
            state_->record(req, res);
            return;
        }

        res.status = 200;
        res.set_header("Content-Length", std::to_string(payload.size()));
        res.set_header("Content-Type", content_type);
        if (!payload.empty()) {
            res.body.assign(reinterpret_cast<const char*>(payload.data()), payload.size());
        }
        state_->record(req, res);
    };

    server_->Get(R"(/files/([^/]+))", [handle_files_impl](const httplib::Request& req,
                                                          httplib::Response& res) {
        handle_files_impl(req, res, req.matches[1].str());
    });
    // Совместимость с путями вида /packages/... (вложенные каталоги перед именем файла).
    server_->Get(R"(/packages/(.+))", [handle_files_impl](const httplib::Request& req,
                                                           httplib::Response& res) {
        const std::string rest = req.matches[1].str();
        const auto slash = rest.rfind('/');
        const std::string fname = (slash == std::string::npos) ? rest : rest.substr(slash + 1);
        handle_files_impl(req, res, fname);
    });

    // --------------------------------------------------------
    // GET /pypi/<pkg>/json и /pypi/<pkg>/<version>/json (PyPI JSON API)
    // --------------------------------------------------------
    auto handle_pypi_json = [this](const httplib::Request& req, httplib::Response& res,
                                   const std::string& pkg_raw,
                                   const std::optional<std::string>& req_version) {
        const std::string pkg = normalize_pkg_key(pkg_raw);
        std::string summary;
        std::vector<MockDistributionFile> dists;
        bool found = false;

        {
            std::lock_guard<std::mutex> lock(state_->mu);
            if (const auto it = state_->packages.find(pkg); it != state_->packages.end()) {
                found = true;
                dists = it->second;
                if (const auto sit = state_->package_summaries.find(pkg);
                    sit != state_->package_summaries.end()) {
                    summary = sit->second;
                }
            }
        }
        if (!found) {
            res.status = 404;
            res.set_content("{\"message\": \"Not Found\"}", "application/json");
            state_->record(req, res);
            return;
        }

        std::map<std::string, std::vector<MockDistributionFile>> by_version;
        for (const auto& d : dists) {
            by_version[d.version].push_back(d);
        }

        const std::string etag = "\"" + sha256_hex(pkg + (req_version ? *req_version : "")) + "\"";
        res.set_header("ETag", etag);
        const std::string if_none_match = req.get_header_value("If-None-Match");
        if (!if_none_match.empty() && if_none_match == etag) {
            res.status = 304;
            res.body.clear();
            state_->record(req, res);
            return;
        }

        if (req_version.has_value()) {
            const auto vit = by_version.find(*req_version);
            if (vit == by_version.end()) {
                res.status = 404;
                res.set_content("{\"message\": \"Not Found\"}", "application/json");
                state_->record(req, res);
                return;
            }
            nlohmann::json info;
            info["name"] = pkg;
            info["version"] = *req_version;
            info["summary"] = summary;
            info["yanked"] = vit->second.front().yanked;
            std::string req_py;
            for (const auto& d : vit->second) {
                if (d.requires_python.has_value()) {
                    req_py = *d.requires_python;
                }
            }
            info["requires_python"] = req_py;
            nlohmann::json urls = nlohmann::json::array();
            for (const auto& d : vit->second) {
                urls.push_back({{"filename", d.filename},
                                {"url", "/files/" + d.filename},
                                {"digests", {{"sha256", d.sha256_hex()}}},
                                {"size", d.bytes.size()},
                                {"packagetype", d.is_sdist() ? "sdist" : "bdist_wheel"},
                                {"yanked", d.yanked},
                                {"requires_python", d.requires_python.value_or("")}});
            }
            nlohmann::json root;
            root["info"] = info;
            root["urls"] = urls;
            res.status = 200;
            res.set_content(root.dump(), "application/json");
            state_->record(req, res);
            return;
        }

        // Полный документ /pypi/<pkg>/json
        nlohmann::json releases = nlohmann::json::object();
        nlohmann::json all_urls = nlohmann::json::array();
        nlohmann::json info;
        info["name"] = pkg;
        info["summary"] = summary;

        for (const auto& [ver, vdists] : by_version) {
            nlohmann::json arr = nlohmann::json::array();
            for (const auto& d : vdists) {
                nlohmann::json fj = {{"filename", d.filename},
                                     {"url", "/files/" + d.filename},
                                     {"digests", {{"sha256", d.sha256_hex()}}},
                                     {"size", d.bytes.size()},
                                     {"packagetype", d.is_sdist() ? "sdist" : "bdist_wheel"},
                                     {"yanked", d.yanked},
                                     {"requires_python", d.requires_python.value_or("")}};
                arr.push_back(fj);
                all_urls.push_back(std::move(fj));
            }
            releases[ver] = std::move(arr);
        }

        nlohmann::json root;
        root["info"] = info;
        root["releases"] = releases;
        root["urls"] = all_urls;
        res.status = 200;
        res.set_content(root.dump(), "application/json");
        state_->record(req, res);
    };

    server_->Get(R"(/pypi/([^/]+)/json)",
                 [handle_pypi_json](const httplib::Request& req, httplib::Response& res) {
                     handle_pypi_json(req, res, req.matches[1].str(), std::nullopt);
                 });
    server_->Get(R"(/pypi/([^/]+)/([^/]+)/json)",
                 [handle_pypi_json](const httplib::Request& req, httplib::Response& res) {
                     handle_pypi_json(req, res, req.matches[1].str(), req.matches[2].str());
                 });

    // --------------------------------------------------------
    // POST /legacy/ (mock Warehouse upload endpoint)
    // --------------------------------------------------------
    auto handle_legacy_upload = [this](const httplib::Request& req, httplib::Response& res) {
        MockUploadCapture capture = parse_multipart(req);
        {
            std::lock_guard<std::mutex> lock(state_->mu);
            state_->uploads.push_back(capture);
        }

        nlohmann::json reply;
        reply["meta"] = {{"api-version", "1.0"}};
        reply["data"] = {{"state", "uploading"}, {"message", "OK"}};
        res.status = 200;
        res.set_content(reply.dump(), "application/json");
        state_->record(req, res);
    };

    server_->Post("/legacy/", handle_legacy_upload);
    server_->Post("/legacy", handle_legacy_upload);
    server_->Post("/", handle_legacy_upload);
}

} // namespace yv::test_util
