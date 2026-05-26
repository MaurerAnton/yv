#pragma once
#include <string>
#include <vector>
#include <memory>
#include <stdexcept>
#include <sstream>

namespace yv {

/// A hint message for user-facing error context.
using Hint = std::string;

/// A collection of user-facing hints for error display.
class Hints {
public:
    Hints() = default;
    explicit Hints(std::vector<Hint> hints) : hints_(std::move(hints)) {}

    static Hints none() { return Hints(); }

    void push(Hint hint) { hints_.push_back(std::move(hint)); }
    void push(const char* hint) { hints_.push_back(hint); }

    const std::vector<Hint>& get() const { return hints_; }
    bool empty() const { return hints_.empty(); }
    size_t size() const { return hints_.size(); }

    auto begin() const { return hints_.begin(); }
    auto end() const { return hints_.end(); }

private:
    std::vector<Hint> hints_;
};

/// A trait for errors that carry user-facing hints.
template<typename ErrorType>
concept HasHints = requires(const ErrorType& e) {
    { e.hints() } -> std::same_as<Hints>;
};

/// Base error class with optional hints.
class Error : public std::runtime_error {
public:
    Error(const std::string& msg) : std::runtime_error(msg) {}
    Error(const std::string& msg, Hints hints)
        : std::runtime_error(msg), hints_(std::move(hints)) {}

    const Hints& hints() const { return hints_; }
    void add_hint(const Hint& hint) { hints_.push(hint); }

private:
    Hints hints_;
};

} // namespace yv
