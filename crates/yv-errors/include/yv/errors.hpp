#pragma once

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace yv {

/// Приоритет отображения пользовательской подсказки (аналог HintOrdering из uv-errors).
enum class HintOrdering {
    First,
    Any,
    Last,
};

/// Пользовательская подсказка с приоритетом и управлением переносом строк.
struct Hint {
    std::string message;
    HintOrdering ordering{HintOrdering::Any};
    bool wrap{true};

    Hint() = default;
    explicit Hint(std::string_view msg, HintOrdering ord = HintOrdering::Any, bool do_wrap = true)
        : message(msg), ordering(ord), wrap(do_wrap) {}
    explicit Hint(std::string msg, HintOrdering ord = HintOrdering::Any, bool do_wrap = true)
        : message(std::move(msg)), ordering(ord), wrap(do_wrap) {}
    Hint(const char* msg, HintOrdering ord = HintOrdering::Any, bool do_wrap = true)
        : message(msg ? msg : ""), ordering(ord), wrap(do_wrap) {}

    Hint with_ordering(HintOrdering ord) const {
        Hint copy = *this;
        copy.ordering = ord;
        return copy;
    }

    Hint with_wrapping(bool do_wrap) const {
        Hint copy = *this;
        copy.wrap = do_wrap;
        return copy;
    }
};

/// Коллекция подсказок с дедупликацией, упорядочиванием и форматированием (аналог Hints из uv-errors).
class Hints {
public:
    Hints() = default;
    explicit Hints(std::vector<Hint> hints) : hints_(std::move(hints)) {}
    Hints(const Hint& h) : hints_{h} {}
    Hints(std::string_view msg) : hints_{Hint(msg)} {}
    Hints(const char* msg) : hints_{Hint(msg ? msg : "")} {}

    /// Пустой набор подсказок.
    static Hints none() { return Hints(); }

    /// Добавить подсказку.
    void push(Hint hint) { hints_.push_back(std::move(hint)); }
    void push(std::string_view msg) { hints_.emplace_back(msg); }
    void push(const char* msg) { hints_.emplace_back(msg ? msg : ""); }

    /// Установить порядок отображения для всех подсказок коллекции.
    Hints with_ordering(HintOrdering ordering) const {
        Hints copy = *this;
        for (auto& h : copy.hints_) {
            h.ordering = ordering;
        }
        return copy;
    }

    /// Расширить коллекцию другой, дедуплицируя по тексту (сохраняя первое вхождение и минимальный ordering).
    void extend(const Hints& other) {
        for (const auto& hint : other.hints_) {
            auto it = std::find_if(hints_.begin(), hints_.end(),
                                   [&](const Hint& e) { return e.message == hint.message; });
            if (it != hints_.end()) {
                if (static_cast<int>(hint.ordering) < static_cast<int>(it->ordering)) {
                    it->ordering = hint.ordering;
                }
                it->wrap = it->wrap && hint.wrap;
            } else {
                hints_.push_back(hint);
            }
        }
    }

    /// Получить подсказки в порядке отображения (First -> Any -> Last, сохраняя порядок вставки).
    std::vector<Hint> ordered() const {
        std::vector<Hint> out;
        out.reserve(hints_.size());
        for (auto ord : {HintOrdering::First, HintOrdering::Any, HintOrdering::Last}) {
            for (const auto& h : hints_) {
                if (h.ordering == ord) {
                    out.push_back(h);
                }
            }
        }
        return out;
    }

    bool empty() const { return hints_.empty(); }
    std::size_t size() const { return hints_.size(); }

    /// Сырой список подсказок (для совместимости).
    const std::vector<Hint>& raw() const { return hints_; }

    /// Список строк сообщений в порядке отображения (для совместимости со старым Hints::get()).
    std::vector<std::string> get() const {
        std::vector<std::string> out;
        for (const auto& h : ordered()) {
            out.push_back(h.message);
        }
        return out;
    }

    /// Итераторы по отформатированным сообщениям в порядке отображения.
    class ConstIterator {
    public:
        explicit ConstIterator(std::vector<std::string> msgs) : msgs_(std::move(msgs)) {}
        const std::string& operator*() const { return msgs_[idx_]; }
        const std::string* operator->() const { return &msgs_[idx_]; }
        ConstIterator& operator++() { ++idx_; return *this; }
        bool operator==(const ConstIterator& other) const { return idx_ == other.idx_; }
        bool operator!=(const ConstIterator& other) const { return idx_ != other.idx_; }
    private:
        std::vector<std::string> msgs_;
        std::size_t idx_{0};
    };

    std::vector<std::string> to_strings() const { return get(); }

    /// Форматированный вывод подсказок с префиксом "hint: " (аналог Display for Hints).
    std::string to_string() const;

private:
    std::vector<Hint> hints_;
};

/// Псевдоним для обратной совместимости.
using HintList = Hints;

/// Адаптер, выводящий ошибку вместе с подсказками (аналог ErrorWithHints).
struct ErrorWithHints {
    std::string error;
    Hints hints;

    ErrorWithHints(std::string err, Hints h = Hints::none())
        : error(std::move(err)), hints(std::move(h)) {}

    std::string to_string() const;
};

/// Концепт для типов ошибок, предоставляющих метод hints().
template <typename ErrorType>
concept HasHints = requires(const ErrorType& e) {
    { e.hints() } -> std::same_as<Hints>;
};

/// Базовый класс ошибки с опциональными подсказками и цепочкой причин.
class Error : public std::runtime_error {
public:
    explicit Error(const std::string& msg) : std::runtime_error(msg) {}
    Error(const std::string& msg, Hints hints)
        : std::runtime_error(msg), hints_(std::move(hints)) {}

    const Hints& hints() const { return hints_; }
    void add_hint(const Hint& hint) { hints_.push(hint); }
    void add_hint(const std::string& hint) { hints_.push(hint); }
    void add_hint(const char* hint) { hints_.push(hint); }

private:
    Hints hints_;
};

/// Диагностическое сообщение с цепочкой причин, опциональными подсказками и кодом.
struct Diagnostic {
    std::string level{"error"};
    std::string message;
    std::vector<std::string> causes;
    Hints hints;
    std::optional<std::string> code;

    std::string to_string() const;
};

/// Цепочка ошибок (аналог ErrorChain в терминологии порта).
struct ErrorChain {
    Hints hints;
    std::string ansi_color{"31"}; // красный по умолчанию

    explicit ErrorChain(Hints h = Hints::none(), std::string color = "31")
        : hints(std::move(h)), ansi_color(std::move(color)) {}

    /// Записать цепочку ошибок в указанный поток (std::ostream).
    void write(const Error& err, std::ostream& out, std::string_view level = "error") const;

    /// Вернуть отформатированную цепочку в виде строки.
    std::string format(const Error& err, std::string_view level = "error") const;
};

/// Опции форматирования цепочки ошибок (аналог ErrorOptions из uv-errors).
struct ErrorOptions {
    std::string level{"error"};
    std::string ansi_color{"31"}; // "31" красный, "33" жёлтый
    bool nested_hints{false};
    std::optional<std::size_t> width_override;
    bool color_enabled{true};

    ErrorOptions& with_level(std::string lvl) {
        level = std::move(lvl);
        return *this;
    }
    ErrorOptions& with_color(std::string ansi) {
        ansi_color = std::move(ansi);
        return *this;
    }
    ErrorOptions& with_nested_hints() {
        nested_hints = true;
        return *this;
    }
    ErrorOptions& with_width_override(std::size_t w) {
        width_override = w;
        return *this;
    }
    ErrorOptions& with_color_enabled(bool enabled) {
        color_enabled = enabled;
        return *this;
    }
};

/// Форматирование количества байт ("1 byte", "2 bytes").
std::string format_bytes(std::uint64_t bytes);

/// Записать цепочку ошибок в поток с заданными опциями (аналог write_error_chain_with_options).
void write_error_chain_with_options(const Error& err,
                                    const Hints& hints,
                                    const ErrorOptions& options,
                                    std::ostream& out);

/// Записать цепочку ошибок с опциями в строку.
std::string format_error_chain_with_options(const Error& err,
                                            const Hints& hints,
                                            const ErrorOptions& options = {});

/// Записать цепочку ошибок на stderr с уровнем "error" и красным цветом.
void write_error_chain(const Error& err, const Hints& hints = Hints::none());

/// Отформатировать Debug-представление каждого звена цепочки ошибок.
std::string debug_error_chain(const std::exception& err);

/// Проверить, является ли исключение / errno ошибкой оборванного канала (BrokenPipe / EPIPE).
bool is_broken_pipe(const std::exception& err);
bool is_broken_pipe_errno(int err_no);

} // namespace yv
