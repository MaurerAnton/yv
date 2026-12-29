#include "yv/distribution_types/file.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <ctime>
#include <iomanip>
#include <sstream>

namespace yv::dist {

namespace {

int64_t to_utc_ms(std::chrono::system_clock::time_point tp) {
    return std::chrono::duration_cast<std::chrono::milliseconds>(tp.time_since_epoch()).count();
}

std::chrono::system_clock::time_point from_utc_ms(int64_t ms) {
    return std::chrono::system_clock::time_point(std::chrono::milliseconds(ms));
}

} // namespace

// ============================================================
// FileLocation
// ============================================================

yv::DisplaySafeUrl FileLocation::resolve(const IndexUrl& base) const {
    if (kind_ == Kind::AbsoluteUrl) {
        return yv::DisplaySafeUrl::parse_relaxed(value_);
    }
    std::string base_url = base.url();
    if (!base_url.empty() && base_url.back() != '/') {
        base_url.push_back('/');
    }
    try {
        return yv::DisplaySafeUrl::parse_relaxed(base_url).join(value_);
    } catch (...) {
        std::string rel = value_;
        while (!rel.empty() && rel.front() == '/') {
            rel.erase(rel.begin());
        }
        return yv::DisplaySafeUrl::parse_relaxed(base_url + rel);
    }
}

// ============================================================
// File
// ============================================================

File::File(std::string filename,
           std::uint64_t size,
           std::string sha256,
           std::chrono::system_clock::time_point upload_time)
    : filename_(std::move(filename)),
      url_(FileLocation::relative(filename_)),
      size_(size),
      sha256_(std::move(sha256)),
      upload_time_(upload_time) {
    if (!sha256_.empty()) {
        try {
            yv::pypi::HashDigest d(yv::pypi::HashAlgorithm::Sha256, sha256_);
            hashes_.insert(std::move(d));
        } catch (...) {
            // Допускаем legacy произвольную строку sha256 без валидации длины дайджеста.
        }
    }
    if (upload_time_ != std::chrono::system_clock::time_point{}) {
        upload_time_utc_ms_ = to_utc_ms(upload_time_);
    }
}

File::File(std::string filename,
           FileLocation url_location,
           yv::pypi::Hashes hashes,
           std::optional<yv::VersionSpecifiers> requires_python,
           std::optional<std::uint64_t> size,
           std::optional<int64_t> upload_time_utc_ms,
           std::optional<yv::pypi::Yanked> yanked,
           std::optional<yv::pypi::CoreMetadataField> dist_info_metadata)
    : filename_(std::move(filename)),
      url_(std::move(url_location)),
      hashes_(std::move(hashes)),
      requires_python_(std::move(requires_python)),
      size_(size.value_or(0)),
      upload_time_utc_ms_(upload_time_utc_ms),
      yanked_(std::move(yanked)),
      dist_info_metadata_(std::move(dist_info_metadata)) {
    if (hashes_.sha256.has_value()) {
        sha256_ = hashes_.sha256->str();
    }
    if (upload_time_utc_ms_.has_value()) {
        upload_time_ = from_utc_ms(*upload_time_utc_ms_);
    }
}

File File::from_simple_metadatum(const yv::pypi::SimpleMetadatum& meta) {
    FileLocation loc;
    if (meta.url.find("://") != std::string::npos) {
        loc = FileLocation::absolute(meta.url);
    } else {
        loc = FileLocation::relative(meta.url);
    }
    std::optional<int64_t> utc_ms;
    if (meta.upload_time_tp.has_value()) {
        utc_ms = to_utc_ms(*meta.upload_time_tp);
    } else if (meta.upload_time.has_value()) {
        if (auto parsed = ExcludeNewer::parse_rfc3339(*meta.upload_time); parsed.has_value()) {
            utc_ms = to_utc_ms(parsed->cutoff());
        }
    }
    std::optional<yv::pypi::CoreMetadataField> cm;
    if (meta.core_metadata.has_value()) {
        cm = *meta.core_metadata;
    }
    return File(meta.filename,
                std::move(loc),
                meta.hashes,
                meta.requires_python,
                meta.size,
                utc_ms,
                meta.yanked,
                std::move(cm));
}

std::optional<std::string_view> File::yanked_reason() const noexcept {
    if (!yanked_.has_value() || !yanked_->is_yanked()) {
        return std::nullopt;
    }
    if (yanked_->kind == yv::pypi::Yanked::Kind::Reason && !yanked_->reason.empty()) {
        return std::string_view(yanked_->reason.str());
    }
    return std::nullopt;
}

std::string File::to_string() const {
    std::ostringstream oss;
    oss << filename_ << " (" << size_ << " bytes, sha256="
        << sha256_.substr(0, 16) << "...)";
    return oss.str();
}

// ============================================================
// ExcludeNewer
// ============================================================

ExcludeNewer::ExcludeNewer(TimePoint cutoff)
    : cutoff_(cutoff), is_set_(true) {}

ExcludeNewer::ExcludeNewer(TimePoint cutoff, PackageOverrides package_overrides)
    : cutoff_(cutoff), is_set_(true), package_overrides_(std::move(package_overrides)) {}

std::optional<ExcludeNewer> ExcludeNewer::parse_rfc3339(std::string_view timestamp) {
    // Поддерживаем формат YYYY-MM-DDTHH:MM:SS (.fraction)? (Z | +HH:MM | -HH:MM).
    if (timestamp.size() < 20) {
        return std::nullopt;
    }
    auto parse_digits = [&](std::size_t pos, std::size_t len, int& out) -> bool {
        if (pos + len > timestamp.size()) return false;
        int val = 0;
        for (std::size_t i = 0; i < len; ++i) {
            char c = timestamp[pos + i];
            if (c < '0' || c > '9') return false;
            val = val * 10 + (c - '0');
        }
        out = val;
        return true;
    };

    int year = 0, month = 0, day = 0, hour = 0, minute = 0, second = 0;
    if (!parse_digits(0, 4, year) || timestamp[4] != '-' ||
        !parse_digits(5, 2, month) || timestamp[7] != '-' ||
        !parse_digits(8, 2, day)) {
        return std::nullopt;
    }
    if (timestamp[10] != 'T' && timestamp[10] != 't' && timestamp[10] != ' ') {
        return std::nullopt;
    }
    if (!parse_digits(11, 2, hour) || timestamp[13] != ':' ||
        !parse_digits(14, 2, minute) || timestamp[16] != ':' ||
        !parse_digits(17, 2, second)) {
        return std::nullopt;
    }
    if (month < 1 || month > 12 || day < 1 || day > 31 ||
        hour > 23 || minute > 59 || second > 60) {
        return std::nullopt;
    }

    std::size_t pos = 19;
    int nanos = 0;
    if (pos < timestamp.size() && timestamp[pos] == '.') {
        ++pos;
        std::size_t digits = 0;
        int scale = 100'000'000;
        while (pos < timestamp.size() && timestamp[pos] >= '0' && timestamp[pos] <= '9') {
            if (digits < 9) {
                nanos += (timestamp[pos] - '0') * scale;
                scale /= 10;
            }
            ++digits;
            ++pos;
        }
        if (digits == 0) {
            return std::nullopt;
        }
    }

    int tz_offset_secs = 0;
    if (pos >= timestamp.size()) {
        return std::nullopt;
    }
    if (timestamp[pos] == 'Z' || timestamp[pos] == 'z') {
        ++pos;
    } else if (timestamp[pos] == '+' || timestamp[pos] == '-') {
        int sign = (timestamp[pos] == '+') ? 1 : -1;
        ++pos;
        int tz_h = 0, tz_m = 0;
        if (!parse_digits(pos, 2, tz_h) || pos + 2 >= timestamp.size() ||
            timestamp[pos + 2] != ':' || !parse_digits(pos + 3, 2, tz_m)) {
            return std::nullopt;
        }
        pos += 5;
        tz_offset_secs = sign * (tz_h * 3600 + tz_m * 60);
    } else {
        return std::nullopt;
    }
    if (pos != timestamp.size()) {
        return std::nullopt;
    }

    std::tm tm{};
    tm.tm_year = year - 1900;
    tm.tm_mon = month - 1;
    tm.tm_mday = day;
    tm.tm_hour = hour;
    tm.tm_min = minute;
    tm.tm_sec = second;
    std::time_t secs = timegm(&tm);
    if (secs == static_cast<std::time_t>(-1) && year != 1969) {
        return std::nullopt;
    }
    int64_t epoch_secs = static_cast<int64_t>(secs) - tz_offset_secs;
    auto tp = std::chrono::system_clock::time_point(
        std::chrono::seconds(epoch_secs) + std::chrono::nanoseconds(nanos));
    return ExcludeNewer(tp);
}

std::string ExcludeNewer::format_rfc3339(TimePoint tp) {
    auto ms = to_utc_ms(tp);
    int64_t secs = ms / 1000;
    int64_t rem = ms % 1000;
    if (rem < 0) {
        rem += 1000;
        --secs;
    }
    std::time_t t = static_cast<std::time_t>(secs);
    std::tm tm{};
    gmtime_r(&t, &tm);
    std::ostringstream oss;
    oss << std::put_time(&tm, "%Y-%m-%dT%H:%M:%S");
    if (rem != 0) {
        char buf[8];
        std::snprintf(buf, sizeof(buf), ".%03lld", static_cast<long long>(rem));
        oss << buf;
    }
    oss << 'Z';
    return oss.str();
}

bool ExcludeNewer::excludes(TimePoint upload_time) const noexcept {
    return is_set_ && upload_time > cutoff_;
}

bool ExcludeNewer::is_excluded(std::optional<TimePoint> upload_time) const noexcept {
    if (!is_set_ || !upload_time.has_value()) {
        return false;
    }
    return *upload_time > cutoff_;
}

bool ExcludeNewer::is_excluded(const yv::PackageName& package,
                               std::optional<TimePoint> upload_time) const noexcept {
    if (!is_set_ || !upload_time.has_value()) {
        return false;
    }
    // Ключи в карте хранятся в нормализованном виде; try_parse не бросает исключений.
    TimePoint effective = cutoff_;
    if (auto norm = yv::PackageName::try_parse(package.as_str()); norm.has_value()) {
        if (auto it = package_overrides_.find(*norm); it != package_overrides_.end()) {
            effective = it->second;
        }
    } else if (auto it = package_overrides_.find(package); it != package_overrides_.end()) {
        effective = it->second;
    }
    return *upload_time > effective;
}

} // namespace yv::dist
