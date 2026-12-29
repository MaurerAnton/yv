#pragma once
// Типы пакетов PubGrub-резолвера (Root, Python, обычный пакет с extra/group/marker)

#include "yv/distribution_types.hpp"
#include "yv/normalize.hpp"
#include "yv/pep440.hpp"
#include "yv/pep508.hpp"

#include <compare>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <variant>

namespace yv::resolver {

/// Приоритет выбора пакета в PubGrub-солвере (соответствует uv-resolver-types::PubGrubPriority)
enum class PubGrubPriority : std::uint8_t {
    Root,
    DirectUrl,
    Singleton,
    Explicit,
    Reverse,
    Unspecified,
};

/// Пакет в графе PubGrub: корень, конкретный Python или именованный пакет с маркером/extra/group
class PubGrubPackage {
public:
    struct RootTag {};
    struct PythonTag {};

    struct PackageData {
        yv::PackageName name;
        std::optional<yv::ExtraName> extra;
        std::optional<yv::GroupName> group;
        yv::MarkerTree marker;

        bool operator==(const PackageData& other) const = default;
        auto operator<=>(const PackageData& other) const = default;
    };

    using Data = std::variant<RootTag, PackageData, PythonTag>;

    /// Конструктор корневого проекта
    PubGrubPackage() : data_(RootTag{}) {}

    /// Конструктор корня
    static PubGrubPackage root() { return PubGrubPackage(); }

    /// Конструктор пакета Python
    static PubGrubPackage python() {
        PubGrubPackage p;
        p.data_ = PythonTag{};
        return p;
    }

    /// Конструктор обычного пакета
    static PubGrubPackage package(yv::PackageName name,
                                  std::optional<yv::ExtraName> extra = std::nullopt,
                                  std::optional<yv::GroupName> group = std::nullopt,
                                  yv::MarkerTree marker = yv::MarkerTree::TRUE()) {
        PubGrubPackage p;
        p.data_ = PackageData{std::move(name), std::move(extra), std::move(group), std::move(marker)};
        return p;
    }

    bool is_root() const noexcept { return std::holds_alternative<RootTag>(data_); }
    bool is_python() const noexcept { return std::holds_alternative<PythonTag>(data_); }
    bool is_package() const noexcept { return std::holds_alternative<PackageData>(data_); }

    const PackageData& as_package() const { return std::get<PackageData>(data_); }
    const Data& data() const noexcept { return data_; }

    const yv::PackageName& name() const {
        static const yv::PackageName empty_name("");
        return is_package() ? as_package().name : empty_name;
    }
    const std::optional<yv::ExtraName>& extra() const { return as_package().extra; }
    const std::optional<yv::GroupName>& group() const { return as_package().group; }
    const yv::MarkerTree& marker() const { return as_package().marker; }

    /// Базовый пакет без extra и group (для поиска зависимостей)
    PubGrubPackage with_extra(std::optional<yv::ExtraName> extra,
                              std::optional<yv::GroupName> group = std::nullopt,
                              yv::MarkerTree marker = yv::MarkerTree::TRUE()) const;

    std::string to_string() const;

    bool operator==(const PubGrubPackage& other) const {
        if (is_root() && other.is_root()) return true;
        if (is_python() && other.is_python()) return true;
        if (is_package() && other.is_package()) {
            const auto& a = as_package();
            const auto& b = other.as_package();
            return a.name == b.name && a.extra == b.extra &&
                   a.group == b.group && a.marker == b.marker;
        }
        return false;
    }

    bool operator!=(const PubGrubPackage& other) const { return !(*this == other); }

    std::strong_ordering operator<=>(const PubGrubPackage& other) const {
        if (auto c = data_.index() <=> other.data_.index(); c != 0) return c;
        if (is_package()) {
            const auto& a = as_package();
            const auto& b = other.as_package();
            if (auto c = a.name <=> b.name; c != 0) return c;
            // extra: nullopt < value
            if (a.extra.has_value() != b.extra.has_value()) {
                return a.extra.has_value() ? std::strong_ordering::greater
                                           : std::strong_ordering::less;
            }
            if (a.extra.has_value()) {
                if (auto c = a.extra->as_str() <=> b.extra->as_str(); c != 0) return c;
            }
            // group: nullopt < value
            if (a.group.has_value() != b.group.has_value()) {
                return a.group.has_value() ? std::strong_ordering::greater
                                           : std::strong_ordering::less;
            }
            if (a.group.has_value()) {
                if (auto c = a.group->as_str() <=> b.group->as_str(); c != 0) return c;
            }
            return a.marker <=> b.marker;
        }
        return std::strong_ordering::equal;
    }

private:
    Data data_;
};

} // namespace yv::resolver

namespace std {

template <>
struct hash<yv::resolver::PubGrubPackage> {
    std::size_t operator()(const yv::resolver::PubGrubPackage& pkg) const noexcept {
        std::size_t seed = std::hash<std::uint8_t>{}(
            static_cast<std::uint8_t>(pkg.data().index()));
        auto combine = [&seed](std::size_t h) {
            seed ^= h + 0x9e3779b97f4a7c15ULL + (seed << 6) + (seed >> 2);
        };
        if (pkg.is_package()) {
            const auto& d = pkg.as_package();
            combine(std::hash<std::string>{}(d.name.normalized()));
            if (d.extra.has_value()) {
                combine(1);
                combine(std::hash<std::string>{}(d.extra->normalized()));
            }
            if (d.group.has_value()) {
                combine(2);
                combine(std::hash<std::string>{}(d.group->normalized()));
            }
            combine(std::hash<std::uint64_t>{}(d.marker.hash()));
        }
        return seed;
    }
};

} // namespace std
