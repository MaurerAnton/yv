// yv-client/retry.cpp: политика повторов, разбор Retry-After и HTTP-date.

#include "yv/client/retry.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <iomanip>
#include <random>
#include <sstream>

namespace yv::client {

namespace {

std::string_view trim_sv(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r' || s.front() == '\n')) {
        s.remove_prefix(1);
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) {
        s.remove_suffix(1);
    }
    return s;
}

bool equals_ignore_case(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

int parse_month(std::string_view m) {
    static constexpr std::array<std::string_view, 12> months = {
        "Jan", "Feb", "Mar", "Apr", "May", "Jun",
        "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"
    };
    for (int i = 0; i < 12; ++i) {
        if (equals_ignore_case(m, months[static_cast<std::size_t>(i)])) {
            return i;
        }
    }
    return -1;
}

int parse_two_digits(std::string_view s) {
    if (s.size() < 2) return -1;
    if (!std::isdigit(static_cast<unsigned char>(s[0])) ||
        !std::isdigit(static_cast<unsigned char>(s[1]))) return -1;
    return (s[0] - '0') * 10 + (s[1] - '0');
}

std::optional<std::tm> make_utc_tm(int year, int mon0, int day, int hour, int min, int sec) {
    if (mon0 < 0 || mon0 > 11 || day < 1 || day > 31 || hour < 0 || hour > 23 ||
        min < 0 || min > 59 || sec < 0 || sec > 60) {
        return std::nullopt;
    }
    std::tm tm{};
    tm.tm_year = year - 1900;
    tm.tm_mon = mon0;
    tm.tm_mday = day;
    tm.tm_hour = hour;
    tm.tm_min = min;
    tm.tm_sec = sec;
    // Проверяем корректность даты через timegm (POSIX/Linux)
    std::tm check = tm;
    std::time_t t = timegm(&check);
    if (t == static_cast<std::time_t>(-1) && check.tm_year != tm.tm_year) {
        return std::nullopt;
    }
    return tm;
}

} // namespace

bool RetryPolicy::is_retryable_status(int status_code) noexcept {
    // Соответствует upstream: 408 Request Timeout, 429 Too Many Requests,
    // 500 Internal Server Error, 502 Bad Gateway, 503 Service Unavailable, 504 Gateway Timeout.
    return status_code == 408 || status_code == 429 || status_code == 500 ||
           status_code == 502 || status_code == 503 || status_code == 504;
}

bool RetryPolicy::is_auth_error(int status_code) noexcept {
    return status_code == 401 || status_code == 403;
}

RetryPolicy RetryPolicy::from_env() {
    RetryPolicy policy;
    if (const char* retries = std::getenv("UV_REQUEST_RETRIES")) {
        std::string_view sv(trim_sv(retries));
        if (!sv.empty()) {
            try {
                long v = std::stol(std::string(sv));
                if (v >= 0 && v <= 100) {
                    policy.max_retries = static_cast<uint32_t>(v);
                }
            } catch (...) {}
        }
    }
    if (const char* max_delay = std::getenv("UV_REQUEST_MAX_RETRY_DELAY")) {
        std::string_view sv(trim_sv(max_delay));
        if (!sv.empty()) {
            try {
                long secs = std::stol(std::string(sv));
                if (secs > 0) {
                    policy.max_delay = std::chrono::seconds(secs);
                }
            } catch (...) {}
        }
    }
    return policy;
}

RetryDecision RetryPolicy::for_response(int status_code,
                                        const std::string& method,
                                        std::string_view retry_after_header,
                                        std::chrono::system_clock::time_point now) const {
    // Как в upstream RetryableStrategy: методы кроме GET/HEAD/OPTIONS/PUT/DELETE не повторяем
    // по статусу, кроме 429/503 если это идемпотентный запрос.
    const bool is_idempotent = (method == "GET" || method == "HEAD" ||
                                method == "OPTIONS" || method == "PUT" ||
                                method == "DELETE");
    if (!is_idempotent) {
        return RetryDecision::None;
    }
    if (status_code == 429 || status_code == 503) {
        // Проверяем, нет ли слишком большого Retry-After — всё равно повторяем в рамках max_retries
        if (!retry_after_header.empty()) {
            if (auto d = parse_retry_after(retry_after_header, now)) {
                if (*d > max_delay) {
                    return RetryDecision::None;
                }
            }
        }
        return RetryDecision::Retry;
    }
    if (is_retryable_status(status_code)) {
        return RetryDecision::Retry;
    }
    return RetryDecision::None;
}

RetryDecision RetryPolicy::for_transport_error(int curl_code,
                                               const std::string& method) const {
    (void)method;
    // Коды CURLE (curl.h):
    // 5: COULDNT_RESOLVE_PROXY, 6: COULDNT_RESOLVE_HOST, 7: COULDNT_CONNECT,
    // 18: PARTIAL_FILE, 28: OPERATION_TIMEDOUT, 35: SSL_CONNECT_ERROR,
    // 52: GOT_NOTHING, 55: SEND_ERROR, 56: RECV_ERROR, 92: HTTP2_STREAM
    switch (curl_code) {
        case 5:
        case 6:
        case 7:
        case 18:
        case 28:
        case 52:
        case 55:
        case 56:
            return RetryDecision::Retry;
        default:
            return RetryDecision::None;
    }
}

std::chrono::milliseconds RetryPolicy::backoff_delay(
    uint32_t attempt,
    std::optional<std::chrono::milliseconds> retry_after,
    uint64_t jitter_seed) const {
    if (retry_after.has_value()) {
        // Если сервер прислал Retry-After, ограничиваем max_delay
        return std::min(*retry_after, max_delay);
    }
    // Экспоненциальная задержка: base_delay * multiplier^(attempt-1), ограниченная max_delay
    double factor = std::pow(multiplier, static_cast<double>(attempt > 0 ? attempt - 1 : 0));
    double ms = static_cast<double>(base_delay.count()) * factor;
    auto capped = std::min<std::chrono::milliseconds>(
        std::chrono::milliseconds(static_cast<int64_t>(std::min(ms, 1e12))),
        max_delay);
    // Полный джиттер [0, capped] (как Jitter::Full в reqwest_retry)
    uint64_t seed = jitter_seed;
    if (seed == 0) {
        std::random_device rd;
        seed = (static_cast<uint64_t>(rd()) << 32) ^ static_cast<uint64_t>(rd());
    }
    std::mt19937_64 rng(seed);
    uint64_t cap_count = static_cast<uint64_t>(std::max<int64_t>(0, capped.count()));
    if (cap_count == 0) {
        return std::chrono::milliseconds(0);
    }
    std::uniform_int_distribution<uint64_t> dist(0, cap_count);
    return std::chrono::milliseconds(static_cast<int64_t>(dist(rng)));
}

std::optional<std::chrono::system_clock::time_point> parse_http_date(std::string_view str) {
    std::string_view s = trim_sv(str);
    if (s.empty()) return std::nullopt;

    // Формат 1: IMF-fixdate / RFC 1123: "Sun, 06 Nov 1994 08:49:37 GMT"
    // Формат 2: RFC 850: "Sunday, 06-Nov-94 08:49:37 GMT"
    // Формат 3: asctime: "Sun Nov  6 08:49:37 1994"
    // Убираем день недели до запятой, если есть
    auto comma = s.find(',');
    std::string_view rest = s;
    if (comma != std::string_view::npos) {
        rest = trim_sv(s.substr(comma + 1));
    }

    // Попробуем IMF-fixdate: DD Mon YYYY HH:MM:SS GMT
    if (rest.size() >= 20 && std::isdigit(static_cast<unsigned char>(rest[0])) &&
        std::isdigit(static_cast<unsigned char>(rest[1])) && rest[2] == ' ') {
        int day = parse_two_digits(rest.substr(0, 2));
        int mon = parse_month(rest.substr(3, 3));
        int year = 0;
        std::size_t pos = 7;
        std::size_t ylen = 0;
        while (pos + ylen < rest.size() && std::isdigit(static_cast<unsigned char>(rest[pos + ylen]))) {
            ++ylen;
        }
        if (ylen == 4) {
            year = std::stoi(std::string(rest.substr(pos, 4)));
            pos += 4;
        } else if (ylen == 2) {
            int yy = std::stoi(std::string(rest.substr(pos, 2)));
            year = yy >= 70 ? 1900 + yy : 2000 + yy;
            pos += 2;
        }
        if (year > 0 && mon >= 0 && pos < rest.size() && rest[pos] == ' ') {
            ++pos;
            if (pos + 8 <= rest.size() && rest[pos + 2] == ':' && rest[pos + 5] == ':') {
                int hh = parse_two_digits(rest.substr(pos, 2));
                int mm = parse_two_digits(rest.substr(pos + 3, 2));
                int ss = parse_two_digits(rest.substr(pos + 6, 2));
                if (auto tm = make_utc_tm(year, mon, day, hh, mm, ss)) {
                    std::time_t t = timegm(&(*tm));
                    return std::chrono::system_clock::from_time_t(t);
                }
            }
        }
    }

    // asctime: "Sun Nov  6 08:49:37 1994"
    if (s.size() >= 24) {
        // Ищем год в конце
        auto last_space = s.rfind(' ');
        if (last_space != std::string_view::npos && s.size() - last_space == 5) {
            std::string_view yr = s.substr(last_space + 1);
            if (std::all_of(yr.begin(), yr.end(), [](unsigned char c) { return std::isdigit(c); })) {
                int year = std::stoi(std::string(yr));
                // "Sun Nov  6 08:49:37 1994"
                if (s.size() >= 19) {
                    int mon = parse_month(s.substr(4, 3));
                    std::string day_s = std::string(trim_sv(s.substr(8, 2)));
                    int day = day_s.empty() ? -1 : std::stoi(day_s);
                    std::string_view time_part = s.substr(11, 8);
                    int hh = parse_two_digits(time_part.substr(0, 2));
                    int mm = parse_two_digits(time_part.substr(3, 2));
                    int ss = parse_two_digits(time_part.substr(6, 2));
                    if (auto tm = make_utc_tm(year, mon, day, hh, mm, ss)) {
                        std::time_t t = timegm(&(*tm));
                        return std::chrono::system_clock::from_time_t(t);
                    }
                }
            }
        }
    }

    return std::nullopt;
}

std::string format_http_date(std::chrono::system_clock::time_point tp) {
    static constexpr std::array<const char*, 7> wdays = {
        "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"
    };
    static constexpr std::array<const char*, 12> months = {
        "Jan", "Feb", "Mar", "Apr", "May", "Jun",
        "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"
    };
    std::time_t t = std::chrono::system_clock::to_time_t(tp);
    std::tm tm{};
    gmtime_r(&t, &tm);
    std::ostringstream oss;
    oss << wdays[static_cast<std::size_t>(tm.tm_wday)] << ", "
        << std::setw(2) << std::setfill('0') << tm.tm_mday << ' '
        << months[static_cast<std::size_t>(tm.tm_mon)] << ' '
        << std::setw(4) << std::setfill('0') << (tm.tm_year + 1900) << ' '
        << std::setw(2) << std::setfill('0') << tm.tm_hour << ':'
        << std::setw(2) << std::setfill('0') << tm.tm_min << ':'
        << std::setw(2) << std::setfill('0') << tm.tm_sec << " GMT";
    return oss.str();
}

std::optional<std::chrono::milliseconds> parse_retry_after(
    std::string_view header_value,
    std::chrono::system_clock::time_point now) {
    std::string_view s = trim_sv(header_value);
    if (s.empty()) return std::nullopt;

    // Сначала пробуем целое число секунд
    bool all_digits = std::all_of(s.begin(), s.end(), [](unsigned char c) {
        return std::isdigit(c);
    });
    if (all_digits) {
        try {
            unsigned long long secs = std::stoull(std::string(s));
            // Ограничим разумным максимумом (сутки), чтобы избежать переполнения
            if (secs > 86400ULL) secs = 86400ULL;
            return std::chrono::milliseconds(static_cast<int64_t>(secs) * 1000LL);
        } catch (...) {
            return std::nullopt;
        }
    }

    // Пробуем HTTP-date
    if (auto dt = parse_http_date(s)) {
        if (*dt <= now) {
            return std::chrono::milliseconds(0);
        }
        auto diff = std::chrono::duration_cast<std::chrono::milliseconds>(*dt - now);
        return diff;
    }
    return std::nullopt;
}

} // namespace yv::client
