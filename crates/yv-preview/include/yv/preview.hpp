#pragma once

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace yv::preview {

/// Перечисление всех preview-фич (полный паритет с uv-preview 0.14.0, 59 вариантов).
enum class PreviewFeature : uint64_t {
    PythonInstallDefault = 1ULL << 0,
    JsonOutput = 1ULL << 1,
    Pylock = 1ULL << 2,
    AddBounds = 1ULL << 3,
    PackageConflicts = 1ULL << 4,
    ExtraBuildDependencies = 1ULL << 5,
    DetectModuleConflicts = 1ULL << 6,
    FormatCommand = 1ULL << 7,
    NativeAuth = 1ULL << 8,
    S3Endpoint = 1ULL << 9,
    CacheSize = 1ULL << 10,
    CachePhysicalSpace = 1ULL << 11,
    InitProjectFlag = 1ULL << 12,
    WorkspaceMetadata = 1ULL << 13,
    WorkspaceDir = 1ULL << 14,
    WorkspaceList = 1ULL << 15,
    SbomExport = 1ULL << 16,
    AuthHelper = 1ULL << 17,
    TargetWorkspaceDiscovery = 1ULL << 18,
    MetadataJson = 1ULL << 19,
    GcsEndpoint = 1ULL << 20,
    AdjustUlimit = 1ULL << 21,
    SpecialCondaEnvNames = 1ULL << 22,
    RelocatableEnvsDefault = 1ULL << 23,
    PublishRequireNormalized = 1ULL << 24,
    AuditCommand = 1ULL << 25,
    ProjectDirectoryMustExist = 1ULL << 26,
    IndexExcludeNewer = 1ULL << 27,
    AzureEndpoint = 1ULL << 28,
    TomlBackwardsCompatibility = 1ULL << 29,
    MalwareCheck = 1ULL << 30,
    VenvSafeClear = 1ULL << 31,
    CheckCommand = 1ULL << 32,
    PackagedInit = 1ULL << 33,
    CentralizedProjectEnvs = 1ULL << 34,
    ToolInstallLocks = 1ULL << 35,
    WorkspaceListScripts = 1ULL << 36,
    IndexHashAlgorithm = 1ULL << 37,
    LockfileFormatCheck = 1ULL << 38,
    LockfileNormalization = 1ULL << 39,
    LockWithoutMetadata = 1ULL << 40,
    RejectDynamicVersionExact = 1ULL << 41,
    IndexByName = 1ULL << 42,
    ArtifactHashFiltering = 1ULL << 43,
    MissingExcludeNewerPackageLock = 1ULL << 44,
    ResolutionInputs = 1ULL << 45,
    BatchExport = 1ULL << 46,
    FrozenLockfile = 1ULL << 47,
    MinimumLibcVersion = 1ULL << 48,
    BuildDependencyCheck = 1ULL << 49,
    BuildLazyImports = 1ULL << 50,
    BuildDependencyHashes = 1ULL << 51,
    WheelVariants = 1ULL << 52,
    Http2KeepAlive = 1ULL << 53,
    ProxyIndex = 1ULL << 54,
    PypiAttestations = 1ULL << 55,
    LocalDateExcludeNewer = 1ULL << 56,
    SystemCertsDefault = 1ULL << 57,
    HardlinkBinaries = 1ULL << 58,
};

/// Ошибка разбора имени preview-фичи.
struct PreviewFeatureParseError : public std::runtime_error {
    PreviewFeatureParseError() : std::runtime_error("Unknown feature flag") {}
};

/// Ошибка пустого имени preview-фичи.
struct EmptyPreviewFeatureNameError : public std::runtime_error {
    EmptyPreviewFeatureNameError() : std::runtime_error("preview feature name cannot be empty") {}
};

/// Пользовательское имя feature-флага: известное или неизвестное (прямая совместимость).
struct MaybePreviewFeature {
    bool known{false};
    PreviewFeature feature{PreviewFeature::PythonInstallDefault};
    std::string unknown_name;

    static MaybePreviewFeature from_str(std::string_view s);

    bool is_known() const { return known; }
    const std::string& name() const;
};

/// Каноническое имя feature-флага в kebab-case (например, "python-install-default").
std::string_view feature_name(PreviewFeature feature);

/// Разобрать feature-флаг из строки (с учётом алиасов "format", "audit", "check").
std::optional<PreviewFeature> parse_feature(std::string_view s);

/// Метаданные feature-флага (имя и алиасы).
struct PreviewFeatureMeta {
    PreviewFeature feature;
    std::string_view name;
    std::string_view alias;
};

/// Все метаданные зарегистрированных preview-фич.
const std::vector<PreviewFeatureMeta>& all_feature_metadata();

/// Битовый набор включённых preview-фич (аналог Preview из uv-preview).
class Preview {
public:
    constexpr Preview() = default;
    constexpr explicit Preview(uint64_t bits) : bits_(bits) {}

    /// Все фичи включены.
    static Preview all();

    /// Создать из списка фич.
    static Preview from_features(const std::vector<PreviewFeature>& features);

    /// Разрешить список имён фич с предупреждениями для неизвестных имён.
    static Preview from_feature_names(const std::vector<MaybePreviewFeature>& names);

    /// Разобрать строку "feature1,feature2" (пустые элементы — ошибка).
    static Preview from_str(std::string_view s);

    /// Проверить включённость одной фичи.
    constexpr bool is_enabled(PreviewFeature flag) const {
        return (bits_ & static_cast<uint64_t>(flag)) != 0;
    }

    /// Включены ли все фичи.
    constexpr bool all_enabled() const {
        return bits_ == all_bits();
    }

    /// Включена ли хотя бы одна фича.
    constexpr bool any_enabled() const {
        return bits_ != 0;
    }

    /// Сырые биты.
    constexpr uint64_t bits() const { return bits_; }

    /// Объединить наборы флагов.
    constexpr Preview operator|(Preview other) const { return Preview(bits_ | other.bits_); }
    constexpr Preview operator&(Preview other) const { return Preview(bits_ & other.bits_); }
    constexpr bool operator==(const Preview& other) const = default;

    /// Отображение в строку ("disabled", "enabled" или список имён через запятую).
    std::string to_string() const;

    static constexpr uint64_t all_bits() {
        // 59 фич (биты 0..58)
        return (1ULL << 59) - 1ULL;
    }

private:
    uint64_t bits_{0};
};

/// Фаза глобальной инициализации preview.
enum class PreviewMode {
    Provisional,
    Final,
    Test,
};

/// Ошибки глобальной инициализации preview.
struct PreviewError : public std::runtime_error {
    enum class Kind { AlreadyFinalized, NotInitialized, InTest };
    Kind kind;

    explicit PreviewError(Kind k)
        : std::runtime_error(
              k == Kind::AlreadyFinalized
                  ? "The preview configuration has already been finalized"
                  : (k == Kind::NotInitialized
                         ? "The preview configuration has not been initialized yet"
                         : "The preview configuration is in test mode and cannot be used"))
        , kind(k) {}
};

/// Разрешить Preview из переменной окружения UV_PREVIEW_FEATURES / YV_PREVIEW_FEATURES.
Preview parse_preview_from_env();

/// Инициализировать глобальную конфигурацию preview.
void set(Preview preview);

/// Зафиксировать (finalize) глобальную конфигурацию preview.
void finalize();

/// Получить текущую глобальную конфигурацию preview.
Preview get();

/// Проверить, включена ли конкретная preview-фича глобально.
bool is_enabled(PreviewFeature flag);

/// Включить все preview-фичи (совместимость с yv-preview).
void enable();

/// Выключить все preview-фичи (совместимость с yv-preview).
void disable();

/// Проверить, включена ли preview-логика глобально (совместимость с yv-preview).
bool enabled();

/// RAII-гард для установки preview-фич в тестах (аналог test::with_features).
class ScopedPreviewFeatures {
public:
    explicit ScopedPreviewFeatures(const std::vector<PreviewFeature>& features = {});
    ~ScopedPreviewFeatures();

    ScopedPreviewFeatures(const ScopedPreviewFeatures&) = delete;
    ScopedPreviewFeatures& operator=(const ScopedPreviewFeatures&) = delete;

private:
    std::optional<Preview> previous_;
    bool previous_was_set_{false};
};

} // namespace yv::preview
