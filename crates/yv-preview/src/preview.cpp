#include "yv/preview.hpp"
#include "yv/static.hpp"
#include "yv/warnings.hpp"

#include <cctype>
#include <cstdlib>
#include <sstream>

namespace yv::preview {

namespace {

struct GlobalPreviewState {
    std::mutex mtx;
    bool initialized{false};
    PreviewMode mode{PreviewMode::Provisional};
    Preview preview{};
};

GlobalPreviewState& global_state() {
    static GlobalPreviewState st;
    return st;
}

std::string trim(std::string_view s) {
    std::size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) {
        ++start;
    }
    std::size_t end = s.size();
    while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) {
        --end;
    }
    return std::string(s.substr(start, end - start));
}

} // anonymous namespace

const std::vector<PreviewFeatureMeta>& all_feature_metadata() {
    static const std::vector<PreviewFeatureMeta> meta = {
        {PreviewFeature::PythonInstallDefault, "python-install-default", ""},
        {PreviewFeature::JsonOutput, "json-output", ""},
        {PreviewFeature::Pylock, "pylock", ""},
        {PreviewFeature::AddBounds, "add-bounds", ""},
        {PreviewFeature::PackageConflicts, "package-conflicts", ""},
        {PreviewFeature::ExtraBuildDependencies, "extra-build-dependencies", ""},
        {PreviewFeature::DetectModuleConflicts, "detect-module-conflicts", ""},
        {PreviewFeature::FormatCommand, "format-command", "format"},
        {PreviewFeature::NativeAuth, "native-auth", ""},
        {PreviewFeature::S3Endpoint, "s3-endpoint", ""},
        {PreviewFeature::CacheSize, "cache-size", ""},
        {PreviewFeature::CachePhysicalSpace, "cache-physical-space", ""},
        {PreviewFeature::InitProjectFlag, "init-project-flag", ""},
        {PreviewFeature::WorkspaceMetadata, "workspace-metadata", ""},
        {PreviewFeature::WorkspaceDir, "workspace-dir", ""},
        {PreviewFeature::WorkspaceList, "workspace-list", ""},
        {PreviewFeature::SbomExport, "sbom-export", ""},
        {PreviewFeature::AuthHelper, "auth-helper", ""},
        {PreviewFeature::TargetWorkspaceDiscovery, "target-workspace-discovery", ""},
        {PreviewFeature::MetadataJson, "metadata-json", ""},
        {PreviewFeature::GcsEndpoint, "gcs-endpoint", ""},
        {PreviewFeature::AdjustUlimit, "adjust-ulimit", ""},
        {PreviewFeature::SpecialCondaEnvNames, "special-conda-env-names", ""},
        {PreviewFeature::RelocatableEnvsDefault, "relocatable-envs-default", ""},
        {PreviewFeature::PublishRequireNormalized, "publish-require-normalized", ""},
        {PreviewFeature::AuditCommand, "audit-command", "audit"},
        {PreviewFeature::ProjectDirectoryMustExist, "project-directory-must-exist", ""},
        {PreviewFeature::IndexExcludeNewer, "index-exclude-newer", ""},
        {PreviewFeature::AzureEndpoint, "azure-endpoint", ""},
        {PreviewFeature::TomlBackwardsCompatibility, "toml-backwards-compatibility", ""},
        {PreviewFeature::MalwareCheck, "malware-check", ""},
        {PreviewFeature::VenvSafeClear, "venv-safe-clear", ""},
        {PreviewFeature::CheckCommand, "check-command", "check"},
        {PreviewFeature::PackagedInit, "packaged-init", ""},
        {PreviewFeature::CentralizedProjectEnvs, "centralized-project-envs", ""},
        {PreviewFeature::ToolInstallLocks, "tool-install-locks", ""},
        {PreviewFeature::WorkspaceListScripts, "workspace-list-scripts", ""},
        {PreviewFeature::IndexHashAlgorithm, "index-hash-algorithm", ""},
        {PreviewFeature::LockfileFormatCheck, "lockfile-format-check", ""},
        {PreviewFeature::LockfileNormalization, "lockfile-normalization", ""},
        {PreviewFeature::LockWithoutMetadata, "lock-without-metadata", ""},
        {PreviewFeature::RejectDynamicVersionExact, "reject-dynamic-version-exact", ""},
        {PreviewFeature::IndexByName, "index-by-name", ""},
        {PreviewFeature::ArtifactHashFiltering, "artifact-hash-filtering", ""},
        {PreviewFeature::MissingExcludeNewerPackageLock, "missing-exclude-newer-package-lock", ""},
        {PreviewFeature::ResolutionInputs, "resolution-inputs", ""},
        {PreviewFeature::BatchExport, "batch-export", ""},
        {PreviewFeature::FrozenLockfile, "frozen-lockfile", ""},
        {PreviewFeature::MinimumLibcVersion, "minimum-libc-version", ""},
        {PreviewFeature::BuildDependencyCheck, "build-dependency-check", ""},
        {PreviewFeature::BuildLazyImports, "build-lazy-imports", ""},
        {PreviewFeature::BuildDependencyHashes, "build-dependency-hashes", ""},
        {PreviewFeature::WheelVariants, "wheel-variants", ""},
        {PreviewFeature::Http2KeepAlive, "http2-keep-alive", ""},
        {PreviewFeature::ProxyIndex, "proxy-index", ""},
        {PreviewFeature::PypiAttestations, "pypi-attestations", ""},
        {PreviewFeature::LocalDateExcludeNewer, "local-date-exclude-newer", ""},
        {PreviewFeature::SystemCertsDefault, "system-certs-default", ""},
        {PreviewFeature::HardlinkBinaries, "hardlink-binaries", ""},
    };
    return meta;
}

std::string_view feature_name(PreviewFeature feature) {
    for (const auto& entry : all_feature_metadata()) {
        if (entry.feature == feature) {
            return entry.name;
        }
    }
    return "";
}

std::optional<PreviewFeature> parse_feature(std::string_view s) {
    for (const auto& entry : all_feature_metadata()) {
        if (entry.name == s) {
            return entry.feature;
        }
        if (!entry.alias.empty() && entry.alias == s) {
            return entry.feature;
        }
    }
    return std::nullopt;
}

MaybePreviewFeature MaybePreviewFeature::from_str(std::string_view s) {
    std::string trimmed = trim(s);
    if (trimmed.empty()) {
        throw EmptyPreviewFeatureNameError();
    }
    if (auto feat = parse_feature(trimmed)) {
        MaybePreviewFeature out;
        out.known = true;
        out.feature = *feat;
        return out;
    }
    MaybePreviewFeature out;
    out.known = false;
    out.unknown_name = trimmed;
    return out;
}

const std::string& MaybePreviewFeature::name() const {
    if (known) {
        static thread_local std::string cached;
        cached = std::string(feature_name(feature));
        return cached;
    }
    return unknown_name;
}

Preview Preview::all() {
    return Preview(all_bits());
}

Preview Preview::from_features(const std::vector<PreviewFeature>& features) {
    uint64_t bits = 0;
    for (auto f : features) {
        bits |= static_cast<uint64_t>(f);
    }
    return Preview(bits);
}

Preview Preview::from_feature_names(const std::vector<MaybePreviewFeature>& names) {
    uint64_t bits = 0;
    for (const auto& name : names) {
        if (name.known) {
            bits |= static_cast<uint64_t>(name.feature);
        } else {
            yv::warn_user_once("Unknown preview feature: `" + name.unknown_name + "`");
        }
    }
    return Preview(bits);
}

Preview Preview::from_str(std::string_view s) {
    std::vector<MaybePreviewFeature> parsed;
    std::size_t start = 0;
    while (true) {
        std::size_t comma = s.find(',', start);
        std::string_view token = (comma == std::string_view::npos)
            ? s.substr(start)
            : s.substr(start, comma - start);
        parsed.push_back(MaybePreviewFeature::from_str(token));
        if (comma == std::string_view::npos) break;
        start = comma + 1;
    }
    return from_feature_names(parsed);
}

std::string Preview::to_string() const {
    if (bits_ == 0) {
        return "disabled";
    }
    if (all_enabled()) {
        return "enabled";
    }
    std::ostringstream out;
    bool first = true;
    for (const auto& entry : all_feature_metadata()) {
        if (is_enabled(entry.feature)) {
            if (!first) out << ",";
            out << entry.name;
            first = false;
        }
    }
    return out.str();
}

Preview parse_preview_from_env() {
    if (auto val = yv::statics::get_env_with_yv_fallback(
            std::string(yv::statics::EnvVars::UV_PREVIEW_FEATURES),
            std::string(yv::statics::EnvVars::YV_PREVIEW_FEATURES))) {
        std::string trimmed = trim(*val);
        if (trimmed.empty()) {
            return Preview();
        }
        try {
            return Preview::from_str(trimmed);
        } catch (const EmptyPreviewFeatureNameError&) {
            return Preview();
        }
    }
    // Совместимость с UV_PREVIEW=1 / YV_PREVIEW=1
    if (auto flag = yv::statics::get_env_with_yv_fallback(
            std::string(yv::statics::EnvVars::UV_PREVIEW),
            std::string(yv::statics::EnvVars::YV_PREVIEW))) {
        std::string t = trim(*flag);
        if (t == "1" || t == "true" || t == "yes" || t == "on") {
            return Preview::all();
        }
    }
    return Preview();
}

void set(Preview preview) {
    auto& st = global_state();
    std::lock_guard<std::mutex> lk(st.mtx);
    st.initialized = true;
    st.mode = PreviewMode::Provisional;
    st.preview = preview;
}

void finalize() {
    auto& st = global_state();
    std::lock_guard<std::mutex> lk(st.mtx);
    if (!st.initialized) {
        throw PreviewError(PreviewError::Kind::NotInitialized);
    }
    if (st.mode == PreviewMode::Final) {
        throw PreviewError(PreviewError::Kind::AlreadyFinalized);
    }
    st.mode = PreviewMode::Final;
}

Preview get() {
    auto& st = global_state();
    std::lock_guard<std::mutex> lk(st.mtx);
    return st.preview;
}

bool is_enabled(PreviewFeature flag) {
    return get().is_enabled(flag);
}

void enable() {
    set(Preview::all());
}

void disable() {
    set(Preview());
}

bool enabled() {
    return get().any_enabled();
}

ScopedPreviewFeatures::ScopedPreviewFeatures(const std::vector<PreviewFeature>& features) {
    auto& st = global_state();
    std::lock_guard<std::mutex> lk(st.mtx);
    if (!st.initialized) {
        st.initialized = true;
        st.mode = PreviewMode::Test;
        previous_was_set_ = false;
    } else {
        previous_ = st.preview;
        previous_was_set_ = true;
    }
    st.preview = Preview::from_features(features);
}

ScopedPreviewFeatures::~ScopedPreviewFeatures() {
    auto& st = global_state();
    std::lock_guard<std::mutex> lk(st.mtx);
    if (previous_was_set_ && previous_.has_value()) {
        st.preview = *previous_;
    } else {
        st.preview = Preview();
    }
}

} // namespace yv::preview
