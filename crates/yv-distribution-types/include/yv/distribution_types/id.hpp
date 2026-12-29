#pragma once

// yv-distribution-types: детерминированные идентификаторы кэша и графа пакетов.
// Порт uv-distribution-types::{DistributionId, ResourceId, PackageId, VersionId}.

#include "yv/normalize.hpp"
#include "yv/pep440.hpp"

#include <compare>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

namespace yv::dist {

// ============================================================
// PackageId — уникальный идентификатор пакета и версии
// ============================================================

class PackageId {
public:
    PackageId() = default;
    PackageId(std::string name, std::string version)
        : name_(std::move(name)), version_(std::move(version)) {}

    static PackageId from_package(const yv::PackageName& name, const yv::Version& version) {
        return PackageId(name.as_str(), version.to_string());
    }

    const std::string& name() const noexcept { return name_; }
    const std::string& version() const noexcept { return version_; }

    /// Нормализованное имя пакета PEP 503 (для сопоставлений и кэша).
    std::string normalized_name() const {
        return yv::PackageName::normalize(name_);
    }

    std::string to_string() const { return name_ + "-" + version_; }

    auto operator<=>(const PackageId&) const = default;
    bool operator==(const PackageId&) const = default;

    struct Hash {
        std::size_t operator()(const PackageId& id) const noexcept {
            std::size_t h1 = std::hash<std::string>{}(id.name_);
            std::size_t h2 = std::hash<std::string>{}(id.version_);
            return h1 ^ (h2 + 0x9e3779b97f4a7c15ULL + (h1 << 6) + (h1 >> 2));
        }
    };

private:
    std::string name_;
    std::string version_;
};

// ============================================================
// VersionId — идентификатор версии пакета (имя + версия + индекс)
// ============================================================

class VersionId {
public:
    VersionId() = default;
    VersionId(std::string name, yv::Version version)
        : name_(std::move(name)), version_(std::move(version)) {}
    VersionId(yv::PackageName name, yv::Version version)
        : name_(name.as_str()), version_(std::move(version)) {}

    const std::string& name() const noexcept { return name_; }
    const yv::Version& version() const noexcept { return version_; }

    std::string to_string() const { return name_ + "-" + version_.to_string(); }

    bool operator==(const VersionId&) const = default;
    auto operator<=>(const VersionId&) const = default;

    struct Hash {
        std::size_t operator()(const VersionId& id) const noexcept {
            std::size_t h1 = std::hash<std::string>{}(id.name_);
            std::size_t h2 = std::hash<yv::Version>{}(id.version_);
            return h1 ^ (h2 + 0x9e3779b97f4a7c15ULL + (h1 << 6) + (h1 >> 2));
        }
    };

private:
    std::string name_;
    yv::Version version_;
};

// ============================================================
// ResourceId — идентификатор ресурса (URL или локальный путь)
// ============================================================

class ResourceId {
public:
    enum class Kind : uint8_t { Url, Path };

    ResourceId() = default;

    static ResourceId from_url(std::string url) {
        ResourceId id;
        id.kind_ = Kind::Url;
        id.value_ = std::move(url);
        return id;
    }

    static ResourceId from_path(std::string path) {
        ResourceId id;
        id.kind_ = Kind::Path;
        id.value_ = std::move(path);
        return id;
    }

    Kind kind() const noexcept { return kind_; }
    const std::string& value() const noexcept { return value_; }
    bool is_url() const noexcept { return kind_ == Kind::Url; }
    bool is_path() const noexcept { return kind_ == Kind::Path; }

    std::string to_string() const { return value_; }

    auto operator<=>(const ResourceId&) const = default;
    bool operator==(const ResourceId&) const = default;

    struct Hash {
        std::size_t operator()(const ResourceId& id) const noexcept {
            std::size_t h1 = std::hash<uint8_t>{}(static_cast<uint8_t>(id.kind_));
            std::size_t h2 = std::hash<std::string>{}(id.value_);
            return h1 ^ (h2 + 0x9e3779b97f4a7c15ULL + (h1 << 6) + (h1 >> 2));
        }
    };

private:
    Kind kind_{Kind::Url};
    std::string value_;
};

// ============================================================
// DistributionId — стабильный ключ кэша дистрибутива
// ============================================================

class DistributionId {
public:
    DistributionId() = default;

    /// Конструктор из PackageId и локации ресурса (URL/путь файла).
    DistributionId(PackageId package, ResourceId resource)
        : package_(std::move(package)), resource_(std::move(resource)) {}

    /// Конструктор из PackageId и строки URL/пути.
    DistributionId(PackageId package, std::string url_or_path)
        : package_(std::move(package)),
          resource_(looks_like_url(url_or_path)
                        ? ResourceId::from_url(std::move(url_or_path))
                        : ResourceId::from_path(std::move(url_or_path))) {}

    /// Упрощённый конструктор из имени, версии и URL.
    DistributionId(std::string name, std::string version, std::string url)
        : DistributionId(PackageId(std::move(name), std::move(version)), std::move(url)) {}

    static DistributionId for_registry(const PackageId& package, std::string url) {
        return DistributionId(package, ResourceId::from_url(std::move(url)));
    }

    static DistributionId for_local_path(const PackageId& package, std::string path) {
        return DistributionId(package, ResourceId::from_path(std::move(path)));
    }

    const PackageId& package() const noexcept { return package_; }
    const ResourceId& resource() const noexcept { return resource_; }

    /// Детерминированный 16-символьный sha256-префикс (паритет с uv-distribution-types).
    std::string short_hash() const;

    /// Детерминированный 64-символьный sha256-хэш идентификатора.
    std::string digest() const;

    std::string to_string() const {
        return package_.to_string() + " @ " + resource_.to_string();
    }

    bool operator==(const DistributionId&) const = default;
    auto operator<=>(const DistributionId&) const = default;

    struct Hash {
        std::size_t operator()(const DistributionId& id) const noexcept {
            std::size_t h1 = PackageId::Hash{}(id.package_);
            std::size_t h2 = ResourceId::Hash{}(id.resource_);
            return h1 ^ (h2 + 0x9e3779b97f4a7c15ULL + (h1 << 6) + (h1 >> 2));
        }
    };

private:
    static bool looks_like_url(std::string_view s) noexcept {
        return s.find("://") != std::string_view::npos;
    }

    PackageId package_;
    ResourceId resource_;
};

} // namespace yv::dist

namespace std {
template <>
struct hash<yv::dist::PackageId> {
    std::size_t operator()(const yv::dist::PackageId& id) const noexcept {
        return yv::dist::PackageId::Hash{}(id);
    }
};

template <>
struct hash<yv::dist::VersionId> {
    std::size_t operator()(const yv::dist::VersionId& id) const noexcept {
        return yv::dist::VersionId::Hash{}(id);
    }
};

template <>
struct hash<yv::dist::ResourceId> {
    std::size_t operator()(const yv::dist::ResourceId& id) const noexcept {
        return yv::dist::ResourceId::Hash{}(id);
    }
};

template <>
struct hash<yv::dist::DistributionId> {
    std::size_t operator()(const yv::dist::DistributionId& id) const noexcept {
        return yv::dist::DistributionId::Hash{}(id);
    }
};
} // namespace std
