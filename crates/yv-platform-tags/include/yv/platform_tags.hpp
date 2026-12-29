#pragma once

// yv-platform-tags: порт uv-platform-tags (PEP 425 / PEP 600 / PEP 703 / PEP 825)
// Содержит:
//   - Обратно совместимый класс yv::PlatformTags
//   - Полный набор типов в пространстве имён yv::tags
//   - Определение версии glibc/musl по заголовкам ELF-бинарников (SharedLibrary)

#include <array>
#include <cstddef>
#include <cstdint>
#include <compare>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <variant>
#include <vector>

namespace yv::tags {

// ============================================================================
// LibcVersion
// ============================================================================

/// Версия libc в формате major.minor (например, 2.31 или 1.2).
struct LibcVersion {
    uint16_t major{0};
    uint16_t minor{0};

    static constexpr LibcVersion make(uint16_t major, uint16_t minor) {
        return LibcVersion{major, minor};
    }

    /// Разбор строки вида `<major>.<minor>`; возвращает ошибку при невалидном формате.
    static std::variant<LibcVersion, std::string> parse(std::string_view value);
    static LibcVersion parse_or_throw(std::string_view value);

    std::string to_string() const;
    auto operator<=>(const LibcVersion&) const = default;
};

// ============================================================================
// CPythonAbiVariants и AbiTag
// ============================================================================

/// Флаги вариантов ABI интерпретатора CPython.
struct CPythonAbiVariants {
    static constexpr uint8_t Freethreading = 1u << 0; // без GIL, Python 3.13+
    static constexpr uint8_t WideUnicode   = 1u << 1; // исторический флаг (3.3+)
    static constexpr uint8_t Debug         = 1u << 2; // отладочная сборка CPython
    static constexpr uint8_t Pymalloc      = 1u << 3; // исторический флаг (до 3.8)

    uint8_t bits{0};

    constexpr CPythonAbiVariants() = default;
    explicit constexpr CPythonAbiVariants(uint8_t b) : bits(b) {}

    constexpr bool contains(uint8_t flag) const { return (bits & flag) != 0; }
    constexpr void insert(uint8_t flag) { bits |= flag; }
    constexpr void remove(uint8_t flag) { bits &= static_cast<uint8_t>(~flag); }
    constexpr bool empty() const { return bits == 0; }

    static std::optional<uint8_t> from_char(char c);

    /// Каноническое строковое представление (порядок: t, d, m, u).
    std::string to_string() const;

    auto operator<=>(const CPythonAbiVariants&) const = default;
};

/// Вид ABI-тега.
enum class AbiKind : uint8_t {
    None,
    Abi3,
    Abi3T,
    CPython,
    PyPy,
    GraalPy,
    Pyston,
};

/// ABI-тег дистрибутива (второй сегмент имени wheel-файла).
struct AbiTag {
    AbiKind kind{AbiKind::None};
    std::optional<std::pair<uint8_t, uint8_t>> python_version;
    std::pair<uint8_t, uint8_t> implementation_version{0, 0};
    CPythonAbiVariants variant{0};

    static AbiTag none() { return AbiTag{AbiKind::None}; }
    static AbiTag abi3() { return AbiTag{AbiKind::Abi3}; }
    static AbiTag abi3t() { return AbiTag{AbiKind::Abi3T}; }
    static AbiTag cpython(uint8_t major, uint8_t minor, CPythonAbiVariants variant = CPythonAbiVariants{}) {
        AbiTag t;
        t.kind = AbiKind::CPython;
        t.python_version = std::make_pair(major, minor);
        t.variant = variant;
        return t;
    }
    static AbiTag pypy(std::optional<std::pair<uint8_t, uint8_t>> py_version,
                       std::pair<uint8_t, uint8_t> impl_version) {
        AbiTag t;
        t.kind = AbiKind::PyPy;
        t.python_version = py_version;
        t.implementation_version = impl_version;
        return t;
    }
    static AbiTag graalpy(std::pair<uint8_t, uint8_t> py_version,
                          std::pair<uint8_t, uint8_t> impl_version) {
        AbiTag t;
        t.kind = AbiKind::GraalPy;
        t.python_version = py_version;
        t.implementation_version = impl_version;
        return t;
    }
    static AbiTag pyston(std::pair<uint8_t, uint8_t> impl_version) {
        AbiTag t;
        t.kind = AbiKind::Pyston;
        t.implementation_version = impl_version;
        return t;
    }

    bool is_stable_abi() const { return kind == AbiKind::Abi3 || kind == AbiKind::Abi3T; }
    std::optional<std::string> pretty() const;
    std::string to_string() const;

    static std::variant<AbiTag, std::string> parse(std::string_view s);
    static AbiTag parse_or_throw(std::string_view s);

    auto operator<=>(const AbiTag&) const = default;
};

// ============================================================================
// LanguageTag
// ============================================================================

/// Вид языкового тега.
enum class LanguageKind : uint8_t {
    None,
    Python,
    CPython,
    PyPy,
    GraalPy,
    Pyston,
    CPythonMajor,
};

/// Языковой тег интерпретатора (первый сегмент имени wheel-файла).
struct LanguageTag {
    LanguageKind kind{LanguageKind::None};
    uint8_t major{0};
    std::optional<uint8_t> minor;

    static LanguageTag none() { return LanguageTag{LanguageKind::None, 0, std::nullopt}; }
    static LanguageTag python(uint8_t major, std::optional<uint8_t> minor = std::nullopt) {
        return LanguageTag{LanguageKind::Python, major, minor};
    }
    static LanguageTag cpython(uint8_t major, uint8_t minor) {
        return LanguageTag{LanguageKind::CPython, major, minor};
    }
    static LanguageTag pypy(uint8_t major, uint8_t minor) {
        return LanguageTag{LanguageKind::PyPy, major, minor};
    }
    static LanguageTag graalpy(uint8_t major, uint8_t minor) {
        return LanguageTag{LanguageKind::GraalPy, major, minor};
    }
    static LanguageTag pyston(uint8_t major, uint8_t minor) {
        return LanguageTag{LanguageKind::Pyston, major, minor};
    }
    static LanguageTag cpython_major(uint8_t major) {
        return LanguageTag{LanguageKind::CPythonMajor, major, std::nullopt};
    }

    std::optional<std::string> pretty() const;
    std::string to_string() const;

    static std::variant<LanguageTag, std::string> parse(std::string_view s);
    static LanguageTag parse_or_throw(std::string_view s);

    auto operator<=>(const LanguageTag&) const = default;
};

// ============================================================================
// Arch (архитектуры platform-тегов PEP 425 / PEP 600)
// ============================================================================

enum class Arch : uint8_t {
    Aarch64,
    Armv5TEL,
    Armv6L,
    Armv7L,
    Powerpc64Le,
    Powerpc64,
    Powerpc,
    X86,
    X86_64,
    S390X,
    LoongArch64,
    Riscv64,
    Wasm32,
};

const char* to_string(Arch arch);
std::string_view arch_name(Arch arch);
std::string_view arch_machine(Arch arch);
std::optional<uint16_t> minimum_manylinux_minor(Arch arch);
std::variant<Arch, std::string> parse_arch(std::string_view s);

// ============================================================================
// Os (операционные системы для platform-тегов)
// ============================================================================

struct Os {
    enum class Kind : uint8_t {
        Manylinux,
        Musllinux,
        Windows,
        Pyodide,
        PyEmscripten,
        Macos,
        FreeBsd,
        NetBsd,
        OpenBsd,
        Dragonfly,
        Illumos,
        Haiku,
        Android,
        Ios,
    };

    Kind kind{Kind::Windows};
    uint16_t major{0};
    uint16_t minor{0};
    uint16_t api_level{0};
    std::string release;
    std::string illumos_arch;
    bool simulator{false};

    static Os manylinux(uint16_t major, uint16_t minor) {
        Os o;
        o.kind = Kind::Manylinux;
        o.major = major;
        o.minor = minor;
        return o;
    }
    static Os musllinux(uint16_t major, uint16_t minor) {
        Os o;
        o.kind = Kind::Musllinux;
        o.major = major;
        o.minor = minor;
        return o;
    }
    static Os windows() {
        Os o;
        o.kind = Kind::Windows;
        return o;
    }
    static Os pyodide(uint16_t major, uint16_t minor) {
        Os o;
        o.kind = Kind::Pyodide;
        o.major = major;
        o.minor = minor;
        return o;
    }
    static Os py_emscripten(uint16_t major, uint16_t minor) {
        Os o;
        o.kind = Kind::PyEmscripten;
        o.major = major;
        o.minor = minor;
        return o;
    }
    static Os macos(uint16_t major, uint16_t minor) {
        Os o;
        o.kind = Kind::Macos;
        o.major = major;
        o.minor = minor;
        return o;
    }
    static Os free_bsd(std::string release) {
        Os o;
        o.kind = Kind::FreeBsd;
        o.release = std::move(release);
        return o;
    }
    static Os net_bsd(std::string release) {
        Os o;
        o.kind = Kind::NetBsd;
        o.release = std::move(release);
        return o;
    }
    static Os open_bsd(std::string release) {
        Os o;
        o.kind = Kind::OpenBsd;
        o.release = std::move(release);
        return o;
    }
    static Os dragonfly(std::string release) {
        Os o;
        o.kind = Kind::Dragonfly;
        o.release = std::move(release);
        return o;
    }
    static Os illumos(std::string release, std::string arch = "") {
        Os o;
        o.kind = Kind::Illumos;
        o.release = std::move(release);
        o.illumos_arch = std::move(arch);
        return o;
    }
    static Os haiku(std::string release) {
        Os o;
        o.kind = Kind::Haiku;
        o.release = std::move(release);
        return o;
    }
    static Os android(uint16_t api_level) {
        Os o;
        o.kind = Kind::Android;
        o.api_level = api_level;
        return o;
    }
    static Os ios(uint16_t major, uint16_t minor, bool simulator) {
        Os o;
        o.kind = Kind::Ios;
        o.major = major;
        o.minor = minor;
        o.simulator = simulator;
        return o;
    }

    /// Определить операционную систему текущей хост-платформы.
    static Os current();

    std::string to_string() const;
    auto operator<=>(const Os&) const = default;
};

// ============================================================================
// CpuInfo, CpuidLeaf и Platform
// ============================================================================

struct CpuidLeaf {
    uint32_t leaf{0};
    uint32_t subleaf{0};
    std::array<uint32_t, 4> registers{0, 0, 0, 0};
    auto operator<=>(const CpuidLeaf&) const = default;
};

struct CpuInfo {
    enum class Kind : uint8_t { Flags, Cpuid, AppleSilicon, LinuxAarch64 };
    Kind kind{Kind::Flags};
    std::string flags;
    std::string brand;
    std::vector<CpuidLeaf> leaves;
    uint64_t xstate{0};
    std::array<uint64_t, 4> hwcaps{0, 0, 0, 0};
    auto operator<=>(const CpuInfo&) const = default;
};

struct Platform {
    Os os_value;
    Arch arch_value{Arch::X86_64};
    std::optional<CpuInfo> cpu_info_value;

    Platform() = default;
    Platform(Os os, Arch arch, std::optional<CpuInfo> cpu_info = std::nullopt)
        : os_value(os), arch_value(arch), cpu_info_value(std::move(cpu_info)) {}

    const Os& os() const { return os_value; }
    Arch arch() const { return arch_value; }
    const std::optional<CpuInfo>& cpu_info() const { return cpu_info_value; }

    /// Автоматическое определение текущей платформы (ОС с версией libc и архитектура).
    static Platform current();

    /// Человекочитаемое описание (например, "Linux x86_64", "macOS aarch64").
    std::string pretty() const;

    bool operator==(const Platform&) const = default;
};

// ============================================================================
// ReleaseArch, BinaryFormat, AndroidAbi, IosMultiarch, PlatformTag
// ============================================================================

/// Непрозрачный суффикс версии и архитектуры для BSD/Solaris/Illumos (нижний регистр ASCII).
struct ReleaseArch {
    std::string value;

    ReleaseArch() = default;
    explicit ReleaseArch(std::string v) : value(std::move(v)) {}

    static std::variant<ReleaseArch, std::string> parse(std::string_view s);
    std::string to_string() const { return value; }
    auto operator<=>(const ReleaseArch&) const = default;
};

enum class BinaryFormat : uint8_t {
    Arm64,
    Fat,
    Fat32,
    Fat64,
    I386,
    Intel,
    Ppc,
    Ppc64,
    Universal,
    Universal2,
    X86_64,
};

std::string_view binary_format_name(BinaryFormat fmt);
std::variant<BinaryFormat, std::string> parse_binary_format(std::string_view s);
std::span<const BinaryFormat> binary_formats_for_arch(Arch arch);
std::span<const BinaryFormat> platform_machines_for_format(BinaryFormat fmt);

enum class AndroidAbi : uint8_t {
    ArmeabiV7a,
    Arm64V8a,
    X86,
    X86_64,
};

std::string_view android_abi_name(AndroidAbi abi);
std::variant<AndroidAbi, std::string> parse_android_abi(std::string_view s);
std::variant<AndroidAbi, std::string> android_abi_from_arch(Arch arch);
Arch android_abi_arch(AndroidAbi abi);

enum class IosMultiarch : uint8_t {
    Arm64Device,
    Arm64Simulator,
    X86_64Simulator,
};

std::string_view ios_multiarch_name(IosMultiarch m);
std::variant<IosMultiarch, std::string> parse_ios_multiarch(std::string_view s);
std::variant<IosMultiarch, std::string> ios_multiarch_from_arch(Arch arch, bool simulator);

/// Вид platform-тега.
enum class PlatformTagKind : uint8_t {
    Any,
    Manylinux,
    Manylinux1,
    Manylinux2010,
    Manylinux2014,
    Linux,
    Musllinux,
    Macos,
    Win32,
    WinAmd64,
    WinArm64,
    WinIa64,
    Android,
    FreeBsd,
    NetBsd,
    OpenBsd,
    Dragonfly,
    Haiku,
    Illumos,
    Solaris,
    Pyodide,
    PyEmscripten,
    Ios,
};

/// Platform-тег дистрибутива (третий сегмент имени wheel-файла).
struct PlatformTag {
    PlatformTagKind kind{PlatformTagKind::Any};
    uint16_t major{0};
    uint16_t minor{0};
    Arch arch{Arch::X86_64};
    BinaryFormat binary_format{BinaryFormat::X86_64};
    AndroidAbi android_abi{AndroidAbi::X86_64};
    ReleaseArch release_arch;
    IosMultiarch ios_multiarch{IosMultiarch::Arm64Device};

    // Фабричные методы для удобства тестов и конструирования
    static PlatformTag any() { return PlatformTag{PlatformTagKind::Any}; }
    static PlatformTag manylinux(uint16_t major, uint16_t minor, Arch arch) {
        PlatformTag t; t.kind = PlatformTagKind::Manylinux; t.major = major; t.minor = minor; t.arch = arch; return t;
    }
    static PlatformTag manylinux1(Arch arch) {
        PlatformTag t; t.kind = PlatformTagKind::Manylinux1; t.arch = arch; return t;
    }
    static PlatformTag manylinux2010(Arch arch) {
        PlatformTag t; t.kind = PlatformTagKind::Manylinux2010; t.arch = arch; return t;
    }
    static PlatformTag manylinux2014(Arch arch) {
        PlatformTag t; t.kind = PlatformTagKind::Manylinux2014; t.arch = arch; return t;
    }
    static PlatformTag linux(Arch arch) {
        PlatformTag t; t.kind = PlatformTagKind::Linux; t.arch = arch; return t;
    }
    static PlatformTag musllinux(uint16_t major, uint16_t minor, Arch arch) {
        PlatformTag t; t.kind = PlatformTagKind::Musllinux; t.major = major; t.minor = minor; t.arch = arch; return t;
    }
    static PlatformTag macos(uint16_t major, uint16_t minor, BinaryFormat fmt) {
        PlatformTag t; t.kind = PlatformTagKind::Macos; t.major = major; t.minor = minor; t.binary_format = fmt; return t;
    }
    static PlatformTag win32() { PlatformTag t; t.kind = PlatformTagKind::Win32; return t; }
    static PlatformTag win_amd64() { PlatformTag t; t.kind = PlatformTagKind::WinAmd64; return t; }
    static PlatformTag win_arm64() { PlatformTag t; t.kind = PlatformTagKind::WinArm64; return t; }
    static PlatformTag win_ia64() { PlatformTag t; t.kind = PlatformTagKind::WinIa64; return t; }
    static PlatformTag android(uint16_t api_level, AndroidAbi abi) {
        PlatformTag t; t.kind = PlatformTagKind::Android; t.major = api_level; t.android_abi = abi; return t;
    }

    std::optional<std::string_view> pretty() const;
    bool is_any() const { return kind == PlatformTagKind::Any; }
    bool is_manylinux() const {
        return kind == PlatformTagKind::Manylinux || kind == PlatformTagKind::Manylinux1 ||
               kind == PlatformTagKind::Manylinux2010 || kind == PlatformTagKind::Manylinux2014;
    }
    bool is_linux() const {
        return is_manylinux() || kind == PlatformTagKind::Musllinux || kind == PlatformTagKind::Linux;
    }
    bool is_macos() const { return kind == PlatformTagKind::Macos; }
    bool is_android() const { return kind == PlatformTagKind::Android; }
    bool is_windows() const {
        return kind == PlatformTagKind::Win32 || kind == PlatformTagKind::WinAmd64 ||
               kind == PlatformTagKind::WinArm64 || kind == PlatformTagKind::WinIa64;
    }
    bool is_arm() const;
    bool is_x86_64() const;
    bool is_x86() const;
    bool is_ppc64le() const;
    bool is_ppc64() const;
    bool is_s390x() const;
    bool is_riscv64() const;
    bool is_loongarch64() const;
    bool is_armv7l() const;
    bool is_armv6l() const;

    std::string to_string() const;
    static std::variant<PlatformTag, std::string> parse(std::string_view s);
    static PlatformTag parse_or_throw(std::string_view s);

    auto operator<=>(const PlatformTag&) const = default;
};

// ============================================================================
// Ошибка определения platform-тегов
// ============================================================================

struct PlatformError : std::runtime_error {
    explicit PlatformError(const std::string& msg) : std::runtime_error(msg) {}
};

/// Список совместимых platform-тегов для заданной платформы в порядке убывания приоритета.
std::variant<std::vector<PlatformTag>, PlatformError> compatible_platform_tags(const Platform& platform);

// ============================================================================
// Теги совместимости и приоритеты
// ============================================================================

/// Приоритет тега (натуральное число >= 1; больше значение — выше приоритет).
struct TagPriority {
    uint32_t value{1};

    constexpr TagPriority() = default;
    explicit constexpr TagPriority(uint32_t v) : value(v) {}

    static std::variant<TagPriority, std::string> from_index(std::size_t index);

    auto operator<=>(const TagPriority&) const = default;
};

/// Детальная причина несовместимости wheel-тега с окружением.
/// Порядок значений соответствует апстриму uv-platform-tags::IncompatibleTag.
enum class IncompatibleTag : uint8_t {
    Variant,
    Invalid,
    Python,
    Abi,
    FreethreadedAbi,
    AbiPythonVersion,
    Platform,
};

/// Результат проверки совместимости: либо совместим с приоритетом, либо причина несовместимости.
struct TagCompatibility {
    bool compatible{false};
    TagPriority priority{1};
    IncompatibleTag incompatible{IncompatibleTag::Invalid};

    static TagCompatibility make_compatible(TagPriority p) {
        TagCompatibility r;
        r.compatible = true;
        r.priority = p;
        return r;
    }
    static TagCompatibility make_incompatible(IncompatibleTag reason) {
        TagCompatibility r;
        r.compatible = false;
        r.incompatible = reason;
        return r;
    }

    bool is_compatible() const { return compatible; }
    const TagPriority& get_priority() const { return priority; }
    IncompatibleTag get_incompatible() const { return incompatible; }

    bool operator==(const TagCompatibility& other) const {
        if (compatible != other.compatible) return false;
        if (compatible) return priority == other.priority;
        return incompatible == other.incompatible;
    }
    std::strong_ordering operator<=>(const TagCompatibility& other) const {
        if (compatible && other.compatible) return priority <=> other.priority;
        if (!compatible && other.compatible) return std::strong_ordering::less;
        if (compatible && !other.compatible) return std::strong_ordering::greater;
        return static_cast<uint8_t>(incompatible) <=> static_cast<uint8_t>(other.incompatible);
    }
};

/// Сжатая группа тегов (например, `py2.py3-none-any`).
/// Поддерживается любая комбинация перечисленных тегов.
struct CompressedTags {
    std::span<const LanguageTag> python_tags;
    std::span<const AbiTag> abi_tags;
    std::span<const PlatformTag> platform_tags;

    static CompressedTags from_vectors(
        const std::vector<LanguageTag>& py,
        const std::vector<AbiTag>& abi,
        const std::vector<PlatformTag>& plat) {
        return CompressedTags{py, abi, plat};
    }
};

/// Опции генерации набора тегов совместимости.
struct TagsOptions {
    bool manylinux_compatible{false};
    bool gil_disabled{false};
    bool debug_enabled{false};
    bool is_cross{false};
};

/// Набор совместимых тегов для заданного интерпретатора Python и платформы.
class Tags {
public:
    using PlatformMap = std::map<PlatformTag, TagPriority>;
    using AbiMap = std::map<AbiTag, PlatformMap>;
    using LanguageMap = std::map<LanguageTag, AbiMap>;

    Tags() = default;

    /// Построить полный упорядоченный набор тегов совместимости.
    static std::variant<Tags, std::string> from_env(
        Platform platform,
        std::pair<uint8_t, uint8_t> python_version,
        std::string_view implementation_name,
        std::pair<uint8_t, uint8_t> implementation_version,
        TagsOptions options = {});

    /// Быстрая проверка совместимости с группой сжатых тегов.
    bool is_compatible(const CompressedTags& wheel_tags) const;

    /// Полная проверка совместимости с приоритетом или причиной несовместимости.
    TagCompatibility compatibility(const CompressedTags& wheel_tags) const;

    /// Проверка совместимости одиночного тега.
    TagCompatibility compatibility_tag(
        const LanguageTag& wheel_python_tag,
        const AbiTag& wheel_abi_tag,
        const PlatformTag& wheel_platform_tag) const;

    /// Наивысший приоритетный языковой тег.
    std::optional<LanguageTag> python_tag() const;
    /// Наивысший приоритетный ABI-тег.
    std::optional<AbiTag> abi_tag() const;
    /// Наивысший приоритетный platform-тег.
    std::optional<PlatformTag> platform_tag() const;

    /// Совместимы ли языковой и ABI-теги (без привязки к платформе).
    bool is_compatible_abi(const LanguageTag& python_tag, const AbiTag& abi_tag) const;

    const Platform& python_platform() const { return python_platform_; }
    std::pair<uint8_t, uint8_t> python_version() const { return python_version_; }
    bool is_freethreaded() const { return is_freethreaded_; }
    bool is_cross() const { return is_cross_; }

    /// Форматированный вывод тегов от высокого приоритета к низкому (по одному в строке).
    std::string to_string() const;

    /// Доступ к внутренней таблице (для тестов/диагностики).
    const LanguageMap& map() const { return map_; }

private:
    friend struct TagsBuilder;
    LanguageMap map_;
    std::optional<std::tuple<LanguageTag, AbiTag, PlatformTag>> best_;
    Platform python_platform_;
    std::pair<uint8_t, uint8_t> python_version_{0, 0};
    bool is_cross_{false};
    bool is_freethreaded_{false};
};

// ============================================================================
// Определение версии glibc / musl по заголовкам ELF-бинарников (SharedLibrary)
// ============================================================================

/// Разобранный ELF-бинарник: интерпретатор PT_INTERP, необходимые библиотеки и версии libc.
class SharedLibrary {
public:
    explicit SharedLibrary(std::filesystem::path path);

    /// Успешно ли удалось разобрать ELF-заголовок.
    bool is_valid() const { return valid_; }
    bool is_elf() const { return valid_; }
    bool is_64bit() const { return is_64bit_; }

    /// Путь к динамическому загрузчику из сегмента PT_INTERP (если присутствует).
    const std::optional<std::string>& interpreter() const { return interpreter_; }

    /// Список DT_NEEDED библиотек (если динамический раздел доступен).
    const std::vector<std::string>& needed_libraries() const { return needed_libraries_; }

    /// Путь к файлу.
    const std::filesystem::path& path() const { return path_; }

private:
    std::filesystem::path path_;
    bool valid_{false};
    bool is_64bit_{false};
    std::optional<std::string> interpreter_;
    std::vector<std::string> needed_libraries_;
};

/// Определить максимальную требуемую версию glibc (теги GLIBC_X.Y в `.gnu.version_r`) для ELF-файла.
std::optional<LibcVersion> glibc_version(const std::filesystem::path& executable);

/// Определить версию musl для ELF-файла (по PT_INTERP `ld-musl-*` и запуску загрузчика).
std::optional<LibcVersion> musl_version(const std::filesystem::path& executable);

/// Разбор вывода `ld.so --version` (glibc) для извлечения версии `major.minor`.
std::optional<LibcVersion> parse_glibc_ld_output(std::string_view output);

/// Разбор вывода `ld-musl-*.so.1` (musl) для извлечения версии `major.minor`.
std::optional<LibcVersion> parse_musl_ld_output(std::string_view output);

/// Определить ОС (Manylinux/Musllinux) и версию libc по ELF-заголовкам исполняемого файла.
std::variant<std::optional<Os>, PlatformError> detect_libc_for_executable(const std::filesystem::path& executable);

} // namespace yv::tags

// ============================================================================
// Специализации std::hash
// ============================================================================

namespace std {

template <> struct hash<yv::tags::AbiTag> {
    std::size_t operator()(const yv::tags::AbiTag& t) const noexcept {
        return std::hash<std::string>{}(t.to_string());
    }
};

template <> struct hash<yv::tags::LanguageTag> {
    std::size_t operator()(const yv::tags::LanguageTag& t) const noexcept {
        return std::hash<std::string>{}(t.to_string());
    }
};

template <> struct hash<yv::tags::PlatformTag> {
    std::size_t operator()(const yv::tags::PlatformTag& t) const noexcept {
        return std::hash<std::string>{}(t.to_string());
    }
};

} // namespace std

// ============================================================================
// Обратно совместимый API yv::PlatformTags
// ============================================================================

namespace yv {

/// Теги совместимости платформ (PEP 425 и PEP 600). Совместимый фасад для старого кода.
class PlatformTags {
public:
    /// Получить теги для текущей платформы.
    static std::vector<std::string> current();

    /// Проверить совместимость wheel-файла с заданным списком тегов.
    static bool compatible(const std::string& wheel_filename, const std::vector<std::string>& tags);

    /// Разобрать три тега из имени wheel-файла (name-ver-py_tag-abi_tag-platform_tag.whl).
    static std::vector<std::string> from_filename(const std::string& filename);

    /// Языковой тег для текущего интерпретатора.
    static std::string python_tag();

    /// ABI-тег для текущего интерпретатора.
    static std::string abi_tag();

    /// Распространённые теги manylinux.
    static std::vector<std::string> manylinux_tags();

    /// Теги macOS.
    static std::vector<std::string> macos_tags();

    /// Теги Windows.
    static std::vector<std::string> windows_tags();

    /// Является ли тег универсальным "none-any".
    static bool is_universal(const std::string& tag);
};

} // namespace yv
