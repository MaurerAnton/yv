#pragma once

// yv-distribution-types: обобщённый Dist, приоритизация и совместимость дистрибутивов
// (порт uv-distribution-types::{dist, compatibility}).

#include "yv/distribution_types/dist_types.hpp"

#include <compare>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <variant>

namespace yv::dist {

// ============================================================
// Dist — обобщённый тип дистрибутива (BuiltDist | SourceDist)
// ============================================================

class Dist {
public:
    using Inner = std::variant<BuiltDist, SourceDist>;

    Dist() : inner_(BuiltDist()) {}
    explicit Dist(BuiltDist b) : inner_(std::move(b)) {}
    explicit Dist(SourceDist s) : inner_(std::move(s)) {}

    bool is_built() const noexcept { return std::holds_alternative<BuiltDist>(inner_); }
    bool is_source() const noexcept { return std::holds_alternative<SourceDist>(inner_); }

    BuiltDist& as_built() { return std::get<BuiltDist>(inner_); }
    const BuiltDist& as_built() const { return std::get<BuiltDist>(inner_); }
    SourceDist& as_source() { return std::get<SourceDist>(inner_); }
    const SourceDist& as_source() const { return std::get<SourceDist>(inner_); }
    const Inner& inner() const noexcept { return inner_; }

    bool is_local() const;
    bool is_editable() const;
    bool is_yanked() const;
    std::optional<std::string> name() const;
    std::optional<yv::Version> version() const;
    std::optional<std::string> filename() const;
    std::optional<IndexUrl> index() const;
    DistributionId distribution_id(const std::string& package_name) const;
    std::string cache_key() const;

    bool operator==(const Dist&) const = default;

private:
    Inner inner_;
};

// ============================================================
// Приоритет, совместимость и несовместимость дистрибутивов
// ============================================================

enum class CompatibleDistKind : std::uint8_t {
    /// Локальный исходный дистрибутив/каталог (наивысший приоритет).
    LocalSource,
    /// Локальный wheel-файл.
    LocalBuilt,
    /// Установленный дистрибутив из окружения (совместимость с uv).
    Installed,
    /// Собранный wheel из индекса или URL.
    Built,
    /// Исходный дистрибутив из индекса, требующий сборки.
    Source,
};

struct PrioritizedDist {
    Dist dist;
    std::size_t priority{0};
    CompatibleDistKind kind{CompatibleDistKind::Built};

    PrioritizedDist() = default;
    PrioritizedDist(Dist d, std::size_t prio, CompatibleDistKind k)
        : dist(std::move(d)), priority(prio), kind(k) {}

    bool has_built() const noexcept {
        return dist.is_built() || kind == CompatibleDistKind::LocalBuilt ||
               kind == CompatibleDistKind::Built;
    }
    bool has_source() const noexcept {
        return dist.is_source() || kind == CompatibleDistKind::LocalSource ||
               kind == CompatibleDistKind::Source;
    }
    bool is_built() const noexcept { return has_built(); }
    bool is_source() const noexcept { return has_source(); }

    bool operator<(const PrioritizedDist& other) const noexcept {
        return priority < other.priority;
    }
    bool operator==(const PrioritizedDist&) const = default;
};

enum class IncompatibleWheel : std::uint8_t {
    /// Python-тег wheel несовместим с целевой версией Python.
    Python,
    /// ABI-тег wheel несовместим с целевым интерпретатором.
    Abi,
    /// Платформенный тег wheel несовместим с целевой платформой.
    Platform,
    /// Вариант сборки (PEP 825) несовместим.
    Variant,
};

enum class IncompatibleSource : std::uint8_t {
    /// Требуется сборка, но сборка запрещена (--only-binary / no-build).
    BuildNotAllowed,
    /// sdist не имеет поддерживаемого расширения архива.
    UnsupportedExtension,
    /// Отсутствует колесо и sdist.
    Missing,
};

struct CompatibleDist {
    enum class Kind : std::uint8_t {
        BuiltWheel,
        SourceDist,
        Installed,
    };

    Kind kind{Kind::BuiltWheel};
    Dist dist;
    std::string tag_priority_note;

    bool is_built() const noexcept { return kind == Kind::BuiltWheel; }
    bool is_source() const noexcept { return kind == Kind::SourceDist; }
    bool is_installed() const noexcept { return kind == Kind::Installed; }

    bool operator==(const CompatibleDist&) const = default;
};

struct IncompatibleDist {
    enum class Kind : std::uint8_t {
        Wheel,
        Source,
    };

    Kind kind{Kind::Wheel};
    IncompatibleWheel wheel_reason{IncompatibleWheel::Platform};
    IncompatibleSource source_reason{IncompatibleSource::BuildNotAllowed};

    static IncompatibleDist from_wheel(IncompatibleWheel reason) {
        IncompatibleDist d;
        d.kind = Kind::Wheel;
        d.wheel_reason = reason;
        return d;
    }

    static IncompatibleDist from_source(IncompatibleSource reason) {
        IncompatibleDist d;
        d.kind = Kind::Source;
        d.source_reason = reason;
        return d;
    }

    std::string to_string() const;

    bool operator==(const IncompatibleDist&) const = default;
};

/// Результат проверки совместимости wheel по тегам.
enum class WheelTagCompatibility : std::uint8_t {
    Compatible,
    IncompatiblePython,
    IncompatibleAbi,
    IncompatiblePlatform,
};

inline std::string_view wheel_tag_compatibility_str(WheelTagCompatibility c) noexcept {
    switch (c) {
        case WheelTagCompatibility::Compatible:            return "compatible";
        case WheelTagCompatibility::IncompatiblePython:    return "incompatible-python";
        case WheelTagCompatibility::IncompatibleAbi:       return "incompatible-abi";
        case WheelTagCompatibility::IncompatiblePlatform:  return "incompatible-platform";
    }
    return "incompatible-platform";
}

} // namespace yv::dist
