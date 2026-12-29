#pragma once

#include "yv/errors.hpp"

#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace yv {

/// Глобальный флаг: включены ли пользовательские предупреждения.
inline std::atomic<bool> WARNINGS_ENABLED{false};

/// Проверить, включены ли пользовательские предупреждения.
inline bool is_enabled() {
    return WARNINGS_ENABLED.load(std::memory_order_relaxed);
}

/// Включить пользовательские предупреждения.
inline void enable() {
    WARNINGS_ENABLED.store(true, std::memory_order_relaxed);
}

/// Удобный алиас.
inline void enable_warnings() { enable(); }

/// Выключить пользовательские предупреждения.
inline void disable() {
    WARNINGS_ENABLED.store(false, std::memory_order_relaxed);
}

/// Удобный алиас.
inline void disable_warnings() { disable(); }

/// Сбросить множество дедупликации предупреждений (для тестов).
void clear_warnings_deduplication();

/// Вывести пользовательское предупреждение в stderr, если предупреждения включены.
void warn_user(const std::string& message);

/// Вывести пользовательское предупреждение один раз (дедупликация по тексту).
void warn_user_once(const std::string& message);

/// Вывести предупреждение с цепочкой причин и подсказками (аналог write_warning_chain).
void write_warning_chain(const std::exception& err,
                         const Hints& hints = Hints::none(),
                         std::ostream* out = nullptr);

/// Вывести предупреждение с цепочкой причин один раз (дедупликация полного отрендеренного текста).
void write_warning_chain_once(const std::exception& err,
                              const Hints& hints = Hints::none(),
                              std::ostream* out = nullptr);

/// Вывести предупреждение с цепочкой причин, если предупреждения включены.
void warn_user_with_chain(const std::exception& err,
                          const Hints& hints = Hints::none());

/// Вывести предупреждение с цепочкой причин один раз, если предупреждения включены.
void warn_user_once_with_chain(const std::exception& err,
                               const Hints& hints = Hints::none());

/// Форматирование цепочки ошибок/предупреждений (совместимость со старым API).
std::string format_error_chain(
    const std::string& message,
    const std::vector<std::string>& sources,
    const std::string& level,
    const std::string& ansi_color);

/// RAII-помощник для временного включения/выключения предупреждений.
class ScopedWarnings {
public:
    explicit ScopedWarnings(bool enable = true)
        : prev_(WARNINGS_ENABLED.exchange(enable, std::memory_order_relaxed)) {}
    ~ScopedWarnings() { WARNINGS_ENABLED.store(prev_, std::memory_order_relaxed); }
    ScopedWarnings(const ScopedWarnings&) = delete;
    ScopedWarnings& operator=(const ScopedWarnings&) = delete;

private:
    bool prev_;
};

} // namespace yv
