#pragma once

// yv-platform: порт uv-platform (определение ОС, архитектуры, libc и target-триплетов)
// Пространство имён: yv::platform

#include "yv/platform_tags.hpp"

#include <compare>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <variant>
#include <vector>

namespace yv::platform {

struct Os;

// ============================================================================
// Ошибки
// ============================================================================

enum class ErrorKind : uint8_t {
    UnknownOs,
    UnknownArch,
    UnknownLibc,
    UnsupportedVariant,
    LibcDetectionError,
    InvalidPlatformFormat,
    OsVersionDetectionError,
    InvalidReleaseArch,
    InvalidAndroidArch,
    InvalidIosSimulatorArch,
    InvalidIosDeviceArch,
};

struct LibcDetectionError : std::runtime_error {
    enum class Kind : uint8_t {
        NoLibcFound,
        MissingBasePath,
        GlibcExtractionMismatch,
        FailedToRun,
        InvalidLdSoOutputGnu,
        InvalidLdSoOutputMusl,
        CoreBinaryParsing,
        NoCommonBinariesFound,
        Io,
    };

    Kind kind{Kind::NoLibcFound};
    std::string detail;

    LibcDetectionError(Kind k, std::string msg)
        : std::runtime_error(std::move(msg)), kind(k), detail(what()) {}
};

struct Error : std::runtime_error {
    ErrorKind kind{ErrorKind::InvalidPlatformFormat};

    Error(ErrorKind k, const std::string& msg)
        : std::runtime_error(msg), kind(k) {}
};

// ============================================================================
// ArchVariant и Arch
// ============================================================================

/// Варианты инструкций для x86_64.
enum class ArchVariant : uint8_t {
    V2, // SSE3, SSE4 (Nehalem+)
    V3, // AVX, AVX2, MOVBE (Haswell+ / Excavator+)
    V4, // AVX-512 (post-2017 Intel)
};

std::string_view to_string(ArchVariant variant);
std::optional<ArchVariant> parse_arch_variant(std::string_view s);

/// Семейство архитектур (аналог target_lexicon::Architecture).
enum class ArchFamily : uint8_t {
    Aarch64,
    Armv5te,
    Armv6,
    Armv7,
    Powerpc,
    Powerpc64,
    Powerpc64le,
    S390x,
    X86_32, // i686
    X86_64,
    LoongArch64,
    Riscv64,
    Wasm32,
};

std::string_view arch_family_name(ArchFamily family);
std::variant<ArchFamily, Error> parse_arch_family(std::string_view s);

/// Архитектура с возможным вариантом инструкций (аналог uv_platform::Arch).
struct Arch {
    ArchFamily family{ArchFamily::X86_64};
    std::optional<ArchVariant> variant;

    Arch() = default;
    Arch(ArchFamily fam, std::optional<ArchVariant> var = std::nullopt)
        : family(fam), variant(var) {}

    static Arch from_env();
    static std::variant<Arch, Error> parse(std::string_view s);
    static Arch from_tags_arch(yv::tags::Arch arch);

    ArchFamily get_family() const { return family; }
    std::optional<ArchVariant> get_variant() const { return variant; }
    bool is_wasm() const { return family == ArchFamily::Wasm32; }

    /// Сравнение архитектур с учётом предпочтений для ОС и нативной архитектуры.
    std::strong_ordering cmp_for_os(const Arch& other, const Os& os, const Arch& native) const;

    std::string to_string() const;

    bool operator==(const Arch& other) const {
        return family == other.family && variant == other.variant;
    }
    bool operator!=(const Arch& other) const { return !(*this == other); }
    std::strong_ordering operator<=>(const Arch& other) const;
};

// ============================================================================
// Os
// ============================================================================

/// Операционная система (аналог uv_platform::Os).
enum class OsKind : uint8_t {
    Linux,
    Macos,
    Windows,
    FreeBsd,
    NetBsd,
    OpenBsd,
    Dragonfly,
    Illumos,
    Haiku,
    Emscripten,
    Ios,
    Solaris,
    Android,
};

struct Os {
    OsKind kind{OsKind::Linux};

    Os() = default;
    explicit Os(OsKind k) : kind(k) {}

    static Os linux() { return Os(OsKind::Linux); }
    static Os macos() { return Os(OsKind::Macos); }
    static Os windows() { return Os(OsKind::Windows); }
    static Os free_bsd() { return Os(OsKind::FreeBsd); }
    static Os net_bsd() { return Os(OsKind::NetBsd); }
    static Os open_bsd() { return Os(OsKind::OpenBsd); }
    static Os dragonfly() { return Os(OsKind::Dragonfly); }
    static Os illumos() { return Os(OsKind::Illumos); }
    static Os haiku() { return Os(OsKind::Haiku); }
    static Os emscripten() { return Os(OsKind::Emscripten); }
    static Os ios() { return Os(OsKind::Ios); }
    static Os solaris() { return Os(OsKind::Solaris); }
    static Os android() { return Os(OsKind::Android); }

    static Os from_env();
    static std::variant<Os, Error> parse(std::string_view s);
    static Os from_tags_os(const yv::tags::Os& os);

    bool is_windows() const { return kind == OsKind::Windows; }
    bool is_emscripten() const { return kind == OsKind::Emscripten; }
    bool is_macos() const { return kind == OsKind::Macos; }
    bool is_linux() const { return kind == OsKind::Linux; }

    /// Может ли эта ОС запускать другую ОС (Emscripten запускается везде, иначе точное совпадение).
    bool supports(const Os& other) const {
        if (other.is_emscripten()) return true;
        return kind == other.kind;
    }

    std::string to_string() const;

    bool operator==(const Os& other) const { return kind == other.kind; }
    bool operator!=(const Os& other) const { return kind != other.kind; }
    std::strong_ordering operator<=>(const Os& other) const {
        return static_cast<uint8_t>(kind) <=> static_cast<uint8_t>(other.kind);
    }
};

// ============================================================================
// Libc
// ============================================================================

/// Окружение libc (аналог target_lexicon::Environment).
enum class LibcEnv : uint8_t {
    Gnu,
    Gnueabi,
    Gnueabihf,
    Musl,
    Musleabi,
    Musleabihf,
    Msvc,
};

std::string_view libc_env_name(LibcEnv env);

/// Libc платформы: либо конкретное окружение, либо none.
struct Libc {
    std::optional<LibcEnv> env;

    Libc() = default;
    explicit Libc(std::optional<LibcEnv> e) : env(e) {}

    static Libc none() { return Libc(std::nullopt); }
    static Libc some(LibcEnv e) { return Libc(e); }
    static Libc gnu() { return Libc(LibcEnv::Gnu); }
    static Libc musl() { return Libc(LibcEnv::Musl); }

    static std::variant<Libc, Error> from_env();
    static std::variant<Libc, Error> parse(std::string_view s);
    static Libc from_tags_os(const yv::tags::Os& os);

    bool is_none() const { return !env.has_value(); }
    bool is_musl() const {
        return env.has_value() &&
               (*env == LibcEnv::Musl || *env == LibcEnv::Musleabi || *env == LibcEnv::Musleabihf);
    }

    std::string to_string() const;

    bool operator==(const Libc& other) const { return env == other.env; }
    bool operator!=(const Libc& other) const { return env != other.env; }
    std::strong_ordering operator<=>(const Libc& other) const {
        return to_string() <=> other.to_string();
    }
};

// ============================================================================
// Platform
// ============================================================================

/// Идентификатор платформы (ОС + архитектура + libc).
struct Platform {
    Os os;
    Arch arch;
    Libc libc;

    Platform() = default;
    Platform(Os o, Arch a, Libc l) : os(o), arch(a), libc(l) {}

    static Platform make(Os o, Arch a, Libc l) { return Platform(o, a, l); }
    static std::variant<Platform, Error> from_parts(std::string_view os,
                                                    std::string_view arch,
                                                    std::string_view libc);
    static std::variant<Platform, Error> from_env();

    /// Разбор строки формата `<os>-<arch>-<libc>` (например, `linux-x86_64-gnu`).
    static std::variant<Platform, Error> parse(std::string_view s);

    /// Разбор стандартного Rust/target-триплета (3 или 4 компонента):
    /// `x86_64-unknown-linux-gnu`, `aarch64-apple-darwin`,
    /// `x86_64-pc-windows-msvc`, `x86_64-unknown-linux-musl` и др.
    static std::variant<Platform, Error> parse_target_triple(std::string_view s);

    static Platform from_tags_platform(const yv::tags::Platform& p);

    /// Поддерживает ли данная платформа запуск указанной платформы.
    bool supports(const Platform& other) const;

    /// Строка формата cargo-dist / python-build-standalone:
    /// например, `x86_64-unknown-linux-gnu`, `aarch64-apple-darwin`,
    /// `x86_64-pc-windows-msvc`, `riscv64gc-unknown-linux-gnu`.
    /// Для ARMv7 с обобщённым `gnu`/`musl` подставляет `gnueabihf`/`musleabihf`.
    std::string as_cargo_dist_triple() const;

    /// Синоним as_cargo_dist_triple для target-триплетов Python (PBS).
    std::string target_triple() const { return as_cargo_dist_triple(); }

    /// Триплет для загрузки Python (python-build-standalone): `armv5tel` -> `armv5te`.
    std::string python_download_triple() const;

    /// Формат отображения: `<os>-<arch>-<libc>` (например, `linux-x86_64-gnu`).
    std::string to_string() const;

    bool operator==(const Platform& other) const {
        return os == other.os && arch == other.arch && libc == other.libc;
    }
    bool operator!=(const Platform& other) const { return !(*this == other); }
    std::strong_ordering operator<=>(const Platform& other) const;
};

// ============================================================================
// Host system information (host.rs)
// ============================================================================

/// Тип ОС хоста (аналог uv_platform::OsType).
struct OsType {
    enum class Kind : uint8_t { Linux, Darwin, Windows };
    Kind kind{Kind::Linux};
    std::string sysname; // для Linux (обычно "Linux")

    static std::optional<OsType> from_env();
    std::string to_string() const;

    bool operator==(const OsType&) const = default;
};

/// Версия ядра ОС (аналог uv_platform::OsRelease).
struct OsRelease {
    enum class Kind : uint8_t { Unix, Windows };
    Kind kind{Kind::Unix};
    std::string unix_release;
    uint32_t win_major{0};
    uint32_t win_minor{0};
    uint32_t win_build{0};
    uint32_t win_revision{0};

    static std::optional<OsRelease> from_env();
    std::string to_string() const;

    bool operator==(const OsRelease&) const = default;
};

/// Идентификатор дистрибутива Linux из /etc/os-release.
struct LinuxDistributionId {
    enum class Kind : uint8_t { Alpine, Debian, Ubuntu, Fedora, Rocky, AlmaLinux, Other };
    Kind kind{Kind::Other};
    std::string raw;

    static LinuxDistributionId parse(std::string_view id);
    std::string to_string() const;

    bool operator==(const LinuxDistributionId&) const = default;
};

/// Разобранные поля /etc/os-release.
struct LinuxOsRelease {
    std::optional<LinuxDistributionId> id;
    std::optional<std::string> name;
    std::optional<std::string> version_id;
    std::optional<std::string> version_codename;

    static LinuxOsRelease parse(std::string_view contents);
    static std::optional<LinuxOsRelease> from_env();

    bool operator==(const LinuxOsRelease&) const = default;
};

// ============================================================================
// Детекция libc и CPU (libc.rs / cpuinfo.rs)
// ============================================================================

/// Проверить, содержит ли строка Features из /proc/cpuinfo флаг аппаратной поддержки float
/// (`vfp` или `fp` как отдельный токен).
bool has_hardware_float_features(std::string_view features);

/// Определить поддержку аппаратного float на Linux ARM (через /proc/cpuinfo).
std::variant<bool, Error> detect_hardware_floating_point_support();

/// Кандидаты путей динамического загрузчика для заданной архитектуры (сначала glibc, потом musl).
std::optional<std::vector<std::string>> dynamic_linker_candidates(const Arch& arch);

/// Найти динамический загрузчик по указанному пути через разбор ELF PT_INTERP.
std::optional<std::filesystem::path> find_ld_path_at(const std::filesystem::path& path);

/// Найти динамический загрузчик в корне `root` для архитектуры `arch`.
std::optional<std::filesystem::path> find_ld_path_from_root_and_arch(const std::filesystem::path& root,
                                                                     const Arch& arch);

/// Найти динамический загрузчик текущей системы.
std::variant<std::filesystem::path, LibcDetectionError> find_ld_path();

/// Разобрать вывод `ld.so --version` (glibc) и вернуть версию libc.
std::optional<yv::tags::LibcVersion> glibc_ld_output_to_version(std::string_view output);

/// Разобрать вывод `ld-musl-*.so.1` (musl) и вернуть версию libc.
std::optional<yv::tags::LibcVersion> musl_ld_output_to_version(std::string_view output);

/// Определить версию glibc/musl из симлинка вида `ld-2.31.so`.
std::optional<yv::tags::LibcVersion> parse_ld_symlink_version(const std::filesystem::path& ld_path);

/// Определить вариант libc на Linux (Manylinux или Musllinux).
std::variant<yv::tags::LibcVersion, LibcDetectionError> detect_linux_libc();

} // namespace yv::platform
