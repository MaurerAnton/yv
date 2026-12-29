#pragma once

// yv-client/retry.hpp: политика повторных попыток с экспоненциальной задержкой,
// джиттером и разбором заголовка Retry-After (порт uv-client/src/retry.rs).

#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace yv::client {

// ============================================================
// Константы таймаутов и повторов (порт uv-client/src/base_client.rs)
// ============================================================

/// Количество повторных попыток по умолчанию (UV_REQUEST_RETRIES).
inline constexpr uint32_t DEFAULT_RETRIES = 3;

/// Максимальное количество перенаправлений (как в reqwest).
inline constexpr uint32_t DEFAULT_MAX_REDIRECTS = 10;

/// Таймаут чтения между порциями данных.
inline constexpr auto DEFAULT_READ_TIMEOUT = std::chrono::seconds(30);

/// Таймаут установки соединения.
inline constexpr auto DEFAULT_CONNECT_TIMEOUT = std::chrono::seconds(10);

// ============================================================
// RetryDecision — результат проверки ответа/ошибки на повторяемость
// ============================================================

enum class RetryDecision : uint8_t {
    /// Повтор не требуется — вернуть ответ/ошибку клиенту.
    None,
    /// Повторить запрос (возможно с учётом Retry-After).
    Retry,
};

// ============================================================
// RetryPolicy — экспоненциальная задержка с джиттером
// ============================================================

class RetryPolicy {
public:
    /// Базовая задержка (по умолчанию 50 мс, как в upstream).
    std::chrono::milliseconds base_delay{50};
    /// Максимальная задержка между попытками.
    std::chrono::milliseconds max_delay{std::chrono::seconds(10)};
    /// Множитель (по умолчанию 10, как в ExponentialBackoff).
    double multiplier{10.0};
    /// Максимальное число повторов.
    uint32_t max_retries{DEFAULT_RETRIES};

    RetryPolicy() = default;

    /// Построить политику из переменных окружения (UV_REQUEST_RETRIES / UV_REQUEST_MAX_RETRY_DELAY).
    static RetryPolicy from_env();

    /// Решить, нужно ли повторять запрос по HTTP-статусу и заголовкам ответа.
    RetryDecision for_response(int status_code,
                               const std::string& method = "GET",
                               std::string_view retry_after_header = {},
                               std::chrono::system_clock::time_point now =
                                   std::chrono::system_clock::now()) const;

    /// Решить, нужно ли повторять запрос по ошибке транспорта (curl error code / errno).
    RetryDecision for_transport_error(int curl_code,
                                      const std::string& method = "GET") const;

    /// Вычислить задержку перед повтором `attempt` (с 1) с джиттером в диапазоне [0, delay].
    std::chrono::milliseconds backoff_delay(uint32_t attempt,
                                            std::optional<std::chrono::milliseconds> retry_after =
                                                std::nullopt,
                                            uint64_t jitter_seed = 0) const;

    /// Проверить, является ли HTTP-статус временной серверной ошибкой.
    static bool is_retryable_status(int status_code) noexcept;

    /// Проверить, является ли HTTP-статус потенциальной ошибкой аутентификации.
    static bool is_auth_error(int status_code) noexcept;
};

// ============================================================
// RetryState — счётчик попыток для одного запроса
// ============================================================

struct RetryState {
    uint32_t attempt{0};
    uint32_t max_retries{DEFAULT_RETRIES};

    bool can_retry() const noexcept { return attempt < max_retries; }
    void record_attempt() noexcept { ++attempt; }
};

// ============================================================
// Разбор заголовка Retry-After (секунды или HTTP-date RFC 7231)
// ============================================================

/// Разобрать значение Retry-After в миллисекунды ожидания относительно `now`.
std::optional<std::chrono::milliseconds> parse_retry_after(
    std::string_view header_value,
    std::chrono::system_clock::time_point now = std::chrono::system_clock::now());

/// Разобрать HTTP-date (IMF-fixdate, RFC 850, asctime) в системное время UTC.
std::optional<std::chrono::system_clock::time_point> parse_http_date(std::string_view str);

/// Форматировать системное время UTC в HTTP-date (IMF-fixdate).
std::string format_http_date(std::chrono::system_clock::time_point tp);

// ============================================================
// Retry-исполнитель (синхронный цикл с вызовом sleep-функции)
// ============================================================

/// Выполнить операцию с повторами согласно политике.
/// `op` возвращает структуру с результатом; `should_retry` определяет необходимость повтора.
/// При тестировании `sleep_fn` позволяет перехватить и избежать реального ожидания.
template <typename Result, typename Op, typename ShouldRetry>
Result execute_with_retry(const RetryPolicy& policy,
                          Op&& op,
                          ShouldRetry&& should_retry,
                          std::optional<std::chrono::milliseconds>* out_last_delay = nullptr,
                          std::function<void(std::chrono::milliseconds)> sleep_fn = {}) {
    uint32_t retries_done = 0;
    while (true) {
        Result res = op();
        std::optional<std::chrono::milliseconds> retry_after =
            should_retry(res, retries_done < policy.max_retries);
        if (!retry_after.has_value() || retries_done >= policy.max_retries) {
            return res;
        }
        ++retries_done;
        // Используем специальный маркер: duration::max() означает "ждать не нужно"
        if (*retry_after == std::chrono::milliseconds::max()) {
            return res;
        }
        auto delay = policy.backoff_delay(retries_done,
                                          (*retry_after == std::chrono::milliseconds(0))
                                              ? std::nullopt
                                              : std::optional<std::chrono::milliseconds>(*retry_after));
        if (out_last_delay) {
            *out_last_delay = delay;
        }
        if (sleep_fn) {
            sleep_fn(delay);
        }
    }
}

} // namespace yv::client
