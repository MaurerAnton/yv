// Реализация генерации набора тегов совместимости (Tags), фасада PlatformTags
// и определения версии glibc/musl по заголовкам ELF-бинарников (SharedLibrary).
#include "yv/platform_tags.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <unordered_map>

#ifdef __unix__
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace yv::tags {

// ============================================================================
// Вспомогательные функции
// ============================================================================

namespace {

bool is_freethreaded_compatible_abi(const AbiTag& abi) {
    switch (abi.kind) {
        case AbiKind::None: return true;
        case AbiKind::Abi3T: return true;
        case AbiKind::CPython:
            return abi.variant.contains(CPythonAbiVariants::Freethreading);
        default: return false;
    }
}

std::string replace_dots_and_dashes(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        if (c == '.' || c == '-') {
            out.push_back('_');
        } else {
            out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        }
    }
    return out;
}

// Вспомогательный класс для накопления списка тегов (аналог Implementation в uv)
struct Implementation {
    enum class Kind { CPython, PyPy, GraalPy, Pyston };
    Kind kind{Kind::CPython};
    CPythonAbiVariants variant{0};

    static std::variant<Implementation, std::string> parse(std::string_view name, CPythonAbiVariants v) {
        if (name == "cpython") return Implementation{Kind::CPython, v};
        if (name == "pypy") return Implementation{Kind::PyPy, {}};
        if (name == "graalpy") return Implementation{Kind::GraalPy, {}};
        if (name == "pyston") return Implementation{Kind::Pyston, {}};
        if (name == "python" || name == "ironpython" || name == "jython") {
            return "Unsupported implementation: `" + std::string(name) + "`";
        }
        return "Unknown implementation: `" + std::string(name) + "`";
    }

    LanguageTag language_tag(std::pair<uint8_t, uint8_t> py_ver) const {
        switch (kind) {
            case Kind::CPython: return LanguageTag::cpython(py_ver.first, py_ver.second);
            case Kind::PyPy: return LanguageTag::pypy(py_ver.first, py_ver.second);
            case Kind::GraalPy: return LanguageTag::graalpy(py_ver.first, py_ver.second);
            case Kind::Pyston: return LanguageTag::pyston(py_ver.first, py_ver.second);
        }
        return LanguageTag::none();
    }

    AbiTag abi_tag(std::pair<uint8_t, uint8_t> py_ver,
                   std::pair<uint8_t, uint8_t> impl_ver) const {
        switch (kind) {
            case Kind::CPython: return AbiTag::cpython(py_ver.first, py_ver.second, variant);
            case Kind::PyPy: return AbiTag::pypy(py_ver, impl_ver);
            case Kind::GraalPy: return AbiTag::graalpy(py_ver, impl_ver);
            case Kind::Pyston: return AbiTag::pyston(impl_ver);
        }
        return AbiTag::none();
    }
};

} // namespace

// ============================================================================
// compatible_platform_tags (порт compatible_tags из uv-platform-tags/src/tags.rs)
// ============================================================================

std::variant<std::vector<PlatformTag>, PlatformError> compatible_platform_tags(const Platform& platform) {
    const Os& os = platform.os();
    const Arch arch = platform.arch();
    std::vector<PlatformTag> result;

    switch (os.kind) {
        case Os::Kind::Manylinux: {
            if (auto min_minor = minimum_manylinux_minor(arch)) {
                if (os.minor >= *min_minor) {
                    for (uint16_t minor = os.minor; ; --minor) {
                        result.push_back(PlatformTag::manylinux(os.major, minor, arch));
                        if (minor == 12) result.push_back(PlatformTag::manylinux2010(arch));
                        if (minor == 17) result.push_back(PlatformTag::manylinux2014(arch));
                        if (minor == 5) result.push_back(PlatformTag::manylinux1(arch));
                        if (minor == *min_minor) break;
                    }
                }
            }
            result.push_back(PlatformTag::linux(arch));
            return result;
        }

        case Os::Kind::Musllinux: {
            for (uint16_t minor = os.minor; ; --minor) {
                result.push_back(PlatformTag::musllinux(os.major, minor, arch));
                if (minor == 0) break;
            }
            result.push_back(PlatformTag::linux(arch));
            return result;
        }

        case Os::Kind::Macos: {
            if (arch == Arch::X86_64) {
                if (os.major == 10) {
                    if (os.minor >= 4) {
                        for (uint16_t minor = os.minor; ; --minor) {
                            for (BinaryFormat fmt : binary_formats_for_arch(arch)) {
                                result.push_back(PlatformTag::macos(10, minor, fmt));
                            }
                            if (minor == 4) break;
                        }
                    }
                } else if (os.major >= 11) {
                    for (uint16_t maj = os.major; maj >= 11; --maj) {
                        for (BinaryFormat fmt : binary_formats_for_arch(arch)) {
                            result.push_back(PlatformTag::macos(maj, 0, fmt));
                        }
                        if (maj == 11) break;
                    }
                    for (uint16_t minor = 16; minor >= 4; --minor) {
                        for (BinaryFormat fmt : binary_formats_for_arch(arch)) {
                            result.push_back(PlatformTag::macos(10, minor, fmt));
                        }
                    }
                } else {
                    return std::variant<std::vector<PlatformTag>, PlatformError>(
                        std::in_place_type<PlatformError>,
                        "Failed to detect the operating system version: Unsupported macOS version: " +
                            std::to_string(os.major));
                }
                return result;
            }
            if (arch == Arch::Aarch64) {
                if (os.major >= 11) {
                    for (uint16_t maj = os.major; maj >= 11; --maj) {
                        for (BinaryFormat fmt : binary_formats_for_arch(arch)) {
                            result.push_back(PlatformTag::macos(maj, 0, fmt));
                        }
                        if (maj == 11) break;
                    }
                }
                for (uint16_t minor = 16; minor >= 4; --minor) {
                    result.push_back(PlatformTag::macos(10, minor, BinaryFormat::Universal2));
                }
                return result;
            }
            return std::variant<std::vector<PlatformTag>, PlatformError>(
                std::in_place_type<PlatformError>,
                "Failed to detect the operating system version: Unsupported operating system and architecture combination: " +
                    os.to_string() + " " + std::string(arch_name(arch)));
        }

        case Os::Kind::Windows: {
            if (arch == Arch::X86) {
                result.push_back(PlatformTag::win32());
                return result;
            }
            if (arch == Arch::X86_64) {
                result.push_back(PlatformTag::win_amd64());
                return result;
            }
            if (arch == Arch::Aarch64) {
                result.push_back(PlatformTag::win_arm64());
                return result;
            }
            return std::variant<std::vector<PlatformTag>, PlatformError>(
                std::in_place_type<PlatformError>,
                "Failed to detect the operating system version: Unsupported operating system and architecture combination: " +
                    os.to_string() + " " + std::string(arch_name(arch)));
        }

        case Os::Kind::FreeBsd:
        case Os::Kind::NetBsd:
        case Os::Kind::OpenBsd: {
            auto rel = replace_dots_and_dashes(os.release);
            std::string ra_str = rel + "_" + std::string(arch_machine(arch));
            auto parsed = ReleaseArch::parse(ra_str);
            if (auto* err = std::get_if<std::string>(&parsed)) {
                return std::variant<std::vector<PlatformTag>, PlatformError>(
                    std::in_place_type<PlatformError>,
                    "Invalid platform release and architecture `" + ra_str + "`: " + *err);
            }
            PlatformTag t;
            t.release_arch = std::get<ReleaseArch>(parsed);
            if (os.kind == Os::Kind::FreeBsd) t.kind = PlatformTagKind::FreeBsd;
            else if (os.kind == Os::Kind::NetBsd) t.kind = PlatformTagKind::NetBsd;
            else t.kind = PlatformTagKind::OpenBsd;
            result.push_back(t);
            return result;
        }

        case Os::Kind::Dragonfly:
        case Os::Kind::Haiku: {
            auto rel = replace_dots_and_dashes(os.release);
            std::string ra_str = rel + "_" + std::string(arch_name(arch));
            auto parsed = ReleaseArch::parse(ra_str);
            if (auto* err = std::get_if<std::string>(&parsed)) {
                return std::variant<std::vector<PlatformTag>, PlatformError>(
                    std::in_place_type<PlatformError>,
                    "Invalid platform release and architecture `" + ra_str + "`: " + *err);
            }
            PlatformTag t;
            t.kind = (os.kind == Os::Kind::Dragonfly) ? PlatformTagKind::Dragonfly : PlatformTagKind::Haiku;
            t.release_arch = std::get<ReleaseArch>(parsed);
            result.push_back(t);
            return result;
        }

        case Os::Kind::Illumos: {
            auto us = os.release.find('_');
            if (us != std::string::npos) {
                std::string maj_str = os.release.substr(0, us);
                uint64_t maj_ver = 0;
                bool ok = !maj_str.empty();
                for (char c : maj_str) {
                    if (c < '0' || c > '9') { ok = false; break; }
                    maj_ver = maj_ver * 10 + static_cast<uint64_t>(c - '0');
                }
                if (!ok) {
                    return std::variant<std::vector<PlatformTag>, PlatformError>(
                        std::in_place_type<PlatformError>,
                        "Failed to detect the operating system version: illumos major version is not a number");
                }
                if (maj_ver >= 5) {
                    auto other = os.release.substr(us + 1);
                    std::string release = std::to_string(maj_ver - 3) + "_" + other;
                    std::string arch_s = std::string(arch_name(arch)) + "_64bit";
                    std::string ra_str = release + "_" + arch_s;
                    auto parsed = ReleaseArch::parse(ra_str);
                    if (auto* err = std::get_if<std::string>(&parsed)) {
                        return std::variant<std::vector<PlatformTag>, PlatformError>(
                            std::in_place_type<PlatformError>,
                            "Invalid platform release and architecture `" + ra_str + "`: " + *err);
                    }
                    PlatformTag t;
                    t.kind = PlatformTagKind::Solaris;
                    t.release_arch = std::get<ReleaseArch>(parsed);
                    result.push_back(t);
                    return result;
                }
            }
            std::string ra_str = os.release + "_" + std::string(arch_name(arch));
            auto parsed = ReleaseArch::parse(ra_str);
            if (auto* err = std::get_if<std::string>(&parsed)) {
                return std::variant<std::vector<PlatformTag>, PlatformError>(
                    std::in_place_type<PlatformError>,
                    "Invalid platform release and architecture `" + ra_str + "`: " + *err);
            }
            PlatformTag t;
            t.kind = PlatformTagKind::Illumos;
            t.release_arch = std::get<ReleaseArch>(parsed);
            result.push_back(t);
            return result;
        }

        case Os::Kind::Android: {
            auto abi_res = android_abi_from_arch(arch);
            if (auto* err = std::get_if<std::string>(&abi_res)) {
                return std::variant<std::vector<PlatformTag>, PlatformError>(
                    std::in_place_type<PlatformError>, *err);
            }
            AndroidAbi abi = std::get<AndroidAbi>(abi_res);
            if (os.api_level >= 16) {
                for (uint16_t ver = os.api_level; ver >= 16; --ver) {
                    result.push_back(PlatformTag::android(ver, abi));
                }
            }
            return result;
        }

        case Os::Kind::Pyodide:
        case Os::Kind::PyEmscripten: {
            if (arch != Arch::Wasm32) {
                return std::variant<std::vector<PlatformTag>, PlatformError>(
                    std::in_place_type<PlatformError>,
                    "Failed to detect the operating system version: Unsupported operating system and architecture combination: " +
                        os.to_string() + " " + std::string(arch_name(arch)));
            }
            PlatformTag em;
            em.kind = PlatformTagKind::PyEmscripten;
            em.major = os.major;
            em.minor = os.minor;
            PlatformTag py;
            py.kind = PlatformTagKind::Pyodide;
            py.major = os.major;
            py.minor = os.minor;
            result.push_back(em);
            result.push_back(py);
            return result;
        }

        case Os::Kind::Ios: {
            auto ma_res = ios_multiarch_from_arch(arch, os.simulator);
            if (auto* err = std::get_if<std::string>(&ma_res)) {
                return std::variant<std::vector<PlatformTag>, PlatformError>(
                    std::in_place_type<PlatformError>, *err);
            }
            IosMultiarch ma = std::get<IosMultiarch>(ma_res);
            if (os.major < 12) {
                return result;
            }
            {
                PlatformTag t;
                t.kind = PlatformTagKind::Ios;
                t.major = os.major;
                t.minor = os.minor;
                t.ios_multiarch = ma;
                result.push_back(t);
            }
            for (uint16_t mn = os.minor; mn > 0; --mn) {
                PlatformTag t;
                t.kind = PlatformTagKind::Ios;
                t.major = os.major;
                t.minor = static_cast<uint16_t>(mn - 1);
                t.ios_multiarch = ma;
                result.push_back(t);
            }
            for (uint16_t maj = static_cast<uint16_t>(os.major - 1); maj >= 12; --maj) {
                for (uint16_t mn = 9; ; --mn) {
                    PlatformTag t;
                    t.kind = PlatformTagKind::Ios;
                    t.major = maj;
                    t.minor = mn;
                    t.ios_multiarch = ma;
                    result.push_back(t);
                    if (mn == 0) break;
                }
                if (maj == 12) break;
            }
            return result;
        }
    }

    return std::variant<std::vector<PlatformTag>, PlatformError>(
        std::in_place_type<PlatformError>,
        "Failed to detect the operating system version: Unsupported operating system and architecture combination");
}

// ============================================================================
// Tags
// ============================================================================

std::variant<Tags, std::string> Tags::from_env(
    Platform platform,
    std::pair<uint8_t, uint8_t> python_version,
    std::string_view implementation_name,
    std::pair<uint8_t, uint8_t> implementation_version,
    TagsOptions options) {
    CPythonAbiVariants variant{0};
    if (options.gil_disabled) {
        if (implementation_name != "cpython") {
            return "Only CPython can be freethreading, not: " + std::string(implementation_name);
        }
        variant.insert(CPythonAbiVariants::Freethreading);
    }
    if (options.debug_enabled) {
        if (implementation_name != "cpython") {
            return "Only CPython can be debug-enabled, not: " + std::string(implementation_name);
        }
        variant.insert(CPythonAbiVariants::Debug);
    }
    if (python_version <= std::make_pair<uint8_t, uint8_t>(3, 7) &&
        implementation_name == "cpython") {
        variant.insert(CPythonAbiVariants::Pymalloc);
    }

    auto impl_res = Implementation::parse(implementation_name, variant);
    if (auto* err = std::get_if<std::string>(&impl_res)) {
        return std::variant<Tags, std::string>(std::in_place_type<std::string>, *err);
    }
    Implementation impl = std::get<Implementation>(impl_res);

    // Определение совместимых platform-тегов
    auto pt_res = compatible_platform_tags(platform);
    if (auto* err = std::get_if<PlatformError>(&pt_res)) {
        return std::variant<Tags, std::string>(std::in_place_type<std::string>, err->what());
    }
    std::vector<PlatformTag> platform_tags = std::get<std::vector<PlatformTag>>(pt_res);
    if (platform.os().kind == Os::Kind::Manylinux && !options.manylinux_compatible) {
        platform_tags.erase(
            std::remove_if(platform_tags.begin(), platform_tags.end(),
                           [](const PlatformTag& t) { return t.is_manylinux(); }),
            platform_tags.end());
    }

    std::vector<std::tuple<LanguageTag, AbiTag, PlatformTag>> ordered_tags;
    ordered_tags.reserve(5 * std::max<size_t>(1, platform_tags.size()) + 32);

    // 1. Точная версия C API
    for (const auto& pt : platform_tags) {
        ordered_tags.emplace_back(
            impl.language_tag(python_version),
            impl.abi_tag(python_version, implementation_version),
            pt);
    }

    // 1a. CPython 3.8+: debug-сборка ABI-совместима с release-сборкой
    if (python_version >= std::make_pair<uint8_t, uint8_t>(3, 8) &&
        impl.kind == Implementation::Kind::CPython &&
        impl.variant.contains(CPythonAbiVariants::Debug)) {
        CPythonAbiVariants non_debug = impl.variant;
        non_debug.remove(CPythonAbiVariants::Debug);
        AbiTag debug_abi = AbiTag::cpython(python_version.first, python_version.second, non_debug);
        for (const auto& pt : platform_tags) {
            ordered_tags.emplace_back(impl.language_tag(python_version), debug_abi, pt);
        }
    }

    // 2. abi3/abi3t и none для CPython
    if (impl.kind == Implementation::Kind::CPython) {
        for (int minor = static_cast<int>(python_version.second); minor >= 2; --minor) {
            const auto ver = std::make_pair(python_version.first, static_cast<uint8_t>(minor));
            if (impl.variant.contains(CPythonAbiVariants::Freethreading)) {
                for (const auto& pt : platform_tags) {
                    ordered_tags.emplace_back(impl.language_tag(ver), AbiTag::abi3t(), pt);
                }
            } else {
                for (const auto& pt : platform_tags) {
                    ordered_tags.emplace_back(impl.language_tag(ver), AbiTag::abi3(), pt);
                }
            }
            if (minor == python_version.second) {
                for (const auto& pt : platform_tags) {
                    ordered_tags.emplace_back(impl.language_tag(ver), AbiTag::none(), pt);
                }
            }
        }
    }

    // 3. Бинарники без ABI (py3X-none-<platform> и py3-none-<platform>)
    for (int minor = static_cast<int>(python_version.second); minor >= 0; --minor) {
        for (const auto& pt : platform_tags) {
            ordered_tags.emplace_back(
                LanguageTag::python(python_version.first, static_cast<uint8_t>(minor)),
                AbiTag::none(),
                pt);
        }
        if (minor == python_version.second) {
            for (const auto& pt : platform_tags) {
                ordered_tags.emplace_back(
                    LanguageTag::python(python_version.first, std::nullopt),
                    AbiTag::none(),
                    pt);
            }
        }
    }

    // 4. Универсальные пакеты (PlatformTag::Any)
    if (impl.kind == Implementation::Kind::CPython) {
        ordered_tags.emplace_back(
            impl.language_tag(python_version),
            AbiTag::none(),
            PlatformTag::any());
    }
    for (int minor = static_cast<int>(python_version.second); minor >= 0; --minor) {
        ordered_tags.emplace_back(
            LanguageTag::python(python_version.first, static_cast<uint8_t>(minor)),
            AbiTag::none(),
            PlatformTag::any());
        if (minor == python_version.second) {
            ordered_tags.emplace_back(
                LanguageTag::python(python_version.first, std::nullopt),
                AbiTag::none(),
                PlatformTag::any());
        }
    }

    Tags tags;
    tags.python_platform_ = platform;
    tags.python_version_ = python_version;
    tags.is_cross_ = options.is_cross;
    tags.is_freethreaded_ = options.gil_disabled;
    if (!ordered_tags.empty()) {
        tags.best_ = ordered_tags.front();
    }

    // Проходим в обратном порядке, как в апстриме: приоритет = (total - idx),
    // try_emplace сохраняет первое вхождение при обратном проходе (паритет с or_insert).
    const std::size_t total = ordered_tags.size();
    for (std::size_t idx = total; idx-- > 0;) {
        const auto& [py, abi, plat] = ordered_tags[idx];
        auto& plat_map = tags.map_[py][abi];
        if (plat_map.find(plat) == plat_map.end()) {
            plat_map.emplace(plat, TagPriority(static_cast<uint32_t>(total - idx)));
        }
    }

    return tags;
}

bool Tags::is_compatible(const CompressedTags& wheel_tags) const {
    for (const auto& wheel_py : wheel_tags.python_tags) {
        auto py_it = map_.find(wheel_py);
        if (py_it == map_.end()) continue;
        for (const auto& wheel_abi : wheel_tags.abi_tags) {
            auto abi_it = py_it->second.find(wheel_abi);
            if (abi_it == py_it->second.end()) continue;
            for (const auto& wheel_plat : wheel_tags.platform_tags) {
                if (abi_it->second.find(wheel_plat) != abi_it->second.end()) {
                    return true;
                }
            }
        }
    }
    return false;
}

TagCompatibility Tags::compatibility(const CompressedTags& wheel_tags) const {
    if (is_freethreaded_) {
        bool any_compat = false;
        for (const auto& abi : wheel_tags.abi_tags) {
            if (is_freethreaded_compatible_abi(abi)) {
                any_compat = true;
                break;
            }
        }
        if (!any_compat) {
            return TagCompatibility::make_incompatible(IncompatibleTag::FreethreadedAbi);
        }
    }

    TagCompatibility best = TagCompatibility::make_incompatible(IncompatibleTag::Invalid);

    for (const auto& wheel_py : wheel_tags.python_tags) {
        auto py_it = map_.find(wheel_py);
        if (py_it == map_.end()) {
            TagCompatibility cand = TagCompatibility::make_incompatible(IncompatibleTag::Python);
            if (cand > best) best = cand;
            continue;
        }
        for (const auto& wheel_abi : wheel_tags.abi_tags) {
            auto abi_it = py_it->second.find(wheel_abi);
            if (abi_it == py_it->second.end()) {
                TagCompatibility cand = TagCompatibility::make_incompatible(IncompatibleTag::Abi);
                if (cand > best) best = cand;
                continue;
            }
            for (const auto& wheel_plat : wheel_tags.platform_tags) {
                auto plat_it = abi_it->second.find(wheel_plat);
                if (plat_it != abi_it->second.end()) {
                    TagCompatibility cand = TagCompatibility::make_compatible(plat_it->second);
                    if (cand > best) best = cand;
                } else {
                    TagCompatibility cand = TagCompatibility::make_incompatible(IncompatibleTag::Platform);
                    if (cand > best) best = cand;
                }
            }
        }
    }

    return best;
}

TagCompatibility Tags::compatibility_tag(
    const LanguageTag& wheel_python_tag,
    const AbiTag& wheel_abi_tag,
    const PlatformTag& wheel_platform_tag) const {
    if (is_freethreaded_ && !is_freethreaded_compatible_abi(wheel_abi_tag)) {
        return TagCompatibility::make_incompatible(IncompatibleTag::FreethreadedAbi);
    }
    auto py_it = map_.find(wheel_python_tag);
    if (py_it == map_.end()) {
        return TagCompatibility::make_incompatible(IncompatibleTag::Python);
    }
    auto abi_it = py_it->second.find(wheel_abi_tag);
    if (abi_it == py_it->second.end()) {
        return TagCompatibility::make_incompatible(IncompatibleTag::Abi);
    }
    auto plat_it = abi_it->second.find(wheel_platform_tag);
    if (plat_it == abi_it->second.end()) {
        return TagCompatibility::make_incompatible(IncompatibleTag::Platform);
    }
    return TagCompatibility::make_compatible(plat_it->second);
}

std::optional<LanguageTag> Tags::python_tag() const {
    if (!best_) return std::nullopt;
    return std::get<0>(*best_);
}

std::optional<AbiTag> Tags::abi_tag() const {
    if (!best_) return std::nullopt;
    return std::get<1>(*best_);
}

std::optional<PlatformTag> Tags::platform_tag() const {
    if (!best_) return std::nullopt;
    return std::get<2>(*best_);
}

bool Tags::is_compatible_abi(const LanguageTag& python_tag, const AbiTag& abi_tag) const {
    auto py_it = map_.find(python_tag);
    if (py_it == map_.end()) return false;
    return py_it->second.find(abi_tag) != py_it->second.end();
}

std::string Tags::to_string() const {
    // Сортируем по убыванию приоритета, как в апстриме Display для Tags
    std::vector<std::pair<uint32_t, std::string>> entries;
    for (const auto& [py, abi_map] : map_) {
        for (const auto& [abi, plat_map] : abi_map) {
            for (const auto& [plat, prio] : plat_map) {
                entries.emplace_back(
                    prio.value,
                    py.to_string() + "-" + abi.to_string() + "-" + plat.to_string());
            }
        }
    }
    std::sort(entries.begin(), entries.end(),
              [](const auto& a, const auto& b) {
                  if (a.first != b.first) return a.first > b.first;
                  return a.second < b.second;
              });
    std::string out;
    for (const auto& [prio, tag_str] : entries) {
        out += tag_str;
        out.push_back('\n');
    }
    return out;
}

// ============================================================================
// Определение версии glibc / musl по ELF-заголовкам (SharedLibrary)
// ============================================================================

namespace {

bool parse_two_u16(std::string_view sv, uint16_t& maj, uint16_t& min) {
    auto dot = sv.find('.');
    if (dot == std::string_view::npos) return false;
    auto parse_part = [](std::string_view p, uint16_t& out) -> bool {
        if (p.empty() || p.size() > 4) return false;
        uint32_t v = 0;
        for (unsigned char c : p) {
            if (c < '0' || c > '9') return false;
            v = v * 10 + static_cast<uint32_t>(c - '0');
        }
        out = static_cast<uint16_t>(v);
        return true;
    };
    return parse_part(sv.substr(0, dot), maj) && parse_part(sv.substr(dot + 1), min);
}

bool parse_glibc_ver_filename(std::string_view version, uint16_t& maj, uint16_t& min) {
    auto dot = version.find('.');
    if (dot == std::string_view::npos) return false;
    auto parse_digits = [](std::string_view p, uint16_t& out) -> bool {
        if (p.empty() || p.size() > 4) return false;
        uint32_t v = 0;
        for (unsigned char c : p) {
            if (c < '0' || c > '9') return false;
            v = v * 10 + static_cast<uint32_t>(c - '0');
        }
        out = static_cast<uint16_t>(v);
        return true;
    };
    return parse_digits(version.substr(0, dot), maj) &&
           parse_digits(version.substr(dot + 1), min);
}

} // namespace

std::optional<LibcVersion> parse_glibc_ld_output(std::string_view output) {
    // Формат: "ld.so (Ubuntu GLIBC 2.39-0ubuntu8.3) stable release version 2.39."
    // Ищем "ld.so (" затем " " затем числа X.Y ровно после закрывающей ")"
    auto pos = output.find("ld.so (");
    if (pos == std::string_view::npos) return std::nullopt;
    pos += 7; // после "ld.so ("
    auto close = output.find(')', pos);
    if (close == std::string_view::npos) return std::nullopt;
    auto after = output.substr(close + 1);
    auto sp = after.find(' ');
    if (sp == std::string_view::npos) return std::nullopt;
    after.remove_prefix(sp + 1);
    // Ищем следующий пробел, после которого идут цифры X.Y
    // В регулярке uv: `ld.so \(.+\) .* ([0-9]+\.[0-9]+)`
    // Это жадный `.* ` до последнего пробела перед `[0-9]+\.[0-9]+`?
    // Проверим: в строке "ld.so (Ubuntu GLIBC 2.39-0ubuntu8.3) stable release version 2.39."
    // после ")" идёт " stable release version 2.39."
    // В `.* ([0-9]+\.[0-9]+)` жадный `.*` ищет последнее совпадение " X.Y":
    // сначала находится "2.39-0ubuntu8.3" внутри скобок (но мы уже вышли за ")"!)
    // После ")": " stable release version 2.39."
    // Внутри " stable release version 2.39." — жадный `.* ` даст последний пробел перед "2.39",
    // т.е. найдёт "2.39". Проверим альтернативу: в "2.39-0ubuntu8.3" после ")" нет дефиса,
    // но если в after есть несколько "X.Y", жадный поиск найдёт последнее.
    // Ищем с конца: последовательность цифр.цифры, перед которой пробел.
    std::optional<LibcVersion> found;
    for (size_t i = 0; i < after.size(); ++i) {
        if (after[i] >= '0' && after[i] <= '9') {
            size_t j = i;
            while (j < after.size() && after[j] >= '0' && after[j] <= '9') ++j;
            if (j < after.size() && after[j] == '.') {
                size_t k = j + 1;
                while (k < after.size() && after[k] >= '0' && after[k] <= '9') ++k;
                if (k > j + 1) {
                    uint16_t maj = 0, min = 0;
                    if (parse_glibc_ver_filename(after.substr(i, k - i), maj, min)) {
                        found = LibcVersion{maj, min};
                        i = k - 1;
                        continue;
                    }
                }
            }
        }
    }
    return found;
}

std::optional<LibcVersion> parse_musl_ld_output(std::string_view output) {
    // Формат: "Version 1.2.4_git20230717"
    auto pos = output.find("Version ");
    if (pos == std::string_view::npos) return std::nullopt;
    pos += 8;
    size_t maj_end = pos;
    while (maj_end < output.size() && output[maj_end] >= '0' && output[maj_end] <= '9') ++maj_end;
    if (maj_end == pos || maj_end >= output.size() || output[maj_end] != '.') return std::nullopt;
    size_t min_end = maj_end + 1;
    while (min_end < output.size() && output[min_end] >= '0' && output[min_end] <= '9') ++min_end;
    if (min_end == maj_end + 1) return std::nullopt;
    uint16_t maj = 0, min = 0;
    if (!parse_glibc_ver_filename(output.substr(pos, min_end - pos), maj, min)) return std::nullopt;
    return LibcVersion{maj, min};
}

namespace {

// Парсинг ELF-файла: PT_INTERP, DT_NEEDED и .gnu.version_r
struct ElfInfo {
    bool valid = false;
    bool is_64 = false;
    bool little_endian = true;
    std::optional<std::string> interpreter;
    std::vector<std::string> needed;
    std::optional<LibcVersion> max_glibc;
};

uint16_t read_u16(const uint8_t* p, bool le) {
    return le ? (static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8))
              : (static_cast<uint16_t>(p[1]) | (static_cast<uint16_t>(p[0]) << 8));
}
uint32_t read_u32(const uint8_t* p, bool le) {
    uint32_t v = 0;
    if (le) {
        for (int i = 0; i < 4; ++i) v |= static_cast<uint32_t>(p[i]) << (8 * i);
    } else {
        for (int i = 0; i < 4; ++i) v = (v << 8) | p[i];
    }
    return v;
}
uint64_t read_u64(const uint8_t* p, bool le) {
    uint64_t v = 0;
    if (le) {
        for (int i = 0; i < 8; ++i) v |= static_cast<uint64_t>(p[i]) << (8 * i);
    } else {
        for (int i = 0; i < 8; ++i) v = (v << 8) | p[i];
    }
    return v;
}

ElfInfo parse_elf_bytes(const std::vector<uint8_t>& data) {
    ElfInfo info;
    if (data.size() < 52) return info;
    if (data[0] != 0x7F || data[1] != 'E' || data[2] != 'L' || data[3] != 'F') return info;
    info.little_endian = (data[5] == 1);
    info.is_64 = (data[4] == 2);

    auto read_cstr = [&](uint64_t off) -> std::string {
        if (off >= data.size()) return {};
        size_t end = static_cast<size_t>(off);
        while (end < data.size() && data[end] != 0) ++end;
        return std::string(reinterpret_cast<const char*>(data.data() + off), end - static_cast<size_t>(off));
    };

    if (info.is_64) {
        if (data.size() < 64) return info;
        uint64_t phoff = read_u64(&data[32], info.little_endian);
        uint16_t phentsize = read_u16(&data[54], info.little_endian);
        uint16_t phnum = read_u16(&data[56], info.little_endian);
        uint64_t shoff = read_u64(&data[40], info.little_endian);
        uint16_t shentsize = read_u16(&data[58], info.little_endian);
        uint16_t shnum = read_u16(&data[60], info.little_endian);

        // PT_INTERP = 3
        for (uint16_t i = 0; i < phnum; ++i) {
            uint64_t off = phoff + static_cast<uint64_t>(i) * phentsize;
            if (off + 56 > data.size()) break;
            uint32_t p_type = read_u32(&data[off], info.little_endian);
            if (p_type == 3) {
                uint64_t p_offset = read_u64(&data[off + 8], info.little_endian);
                uint64_t p_filesz = read_u64(&data[off + 32], info.little_endian);
                if (p_offset < data.size() && p_filesz > 0) {
                    size_t len = static_cast<size_t>(
                        std::min<uint64_t>(p_filesz, data.size() - p_offset));
                    while (len > 0 && data[p_offset + len - 1] == 0) --len;
                    info.interpreter.emplace(
                        reinterpret_cast<const char*>(data.data() + p_offset), len);
                }
            }
        }

        // Поиск SHT_DYNAMIC (2), SHT_DYNSYM (11), SHT_GNU_versym (0x6fffffff), SHT_GNU_verneed (0x6ffffffe)
        uint64_t dyn_off = 0, dyn_size = 0;
        uint64_t dynstr_off = 0, dynstr_size = 0;
        uint64_t verneed_off = 0, verneed_size = 0;
        uint16_t verneed_link = 0;
        for (uint16_t i = 0; i < shnum; ++i) {
            uint64_t off = shoff + static_cast<uint64_t>(i) * shentsize;
            if (off + 64 > data.size()) break;
            uint32_t sh_type = read_u32(&data[off + 4], info.little_endian);
            uint64_t sh_offset = read_u64(&data[off + 24], info.little_endian);
            uint64_t sh_size = read_u64(&data[off + 32], info.little_endian);
            uint32_t sh_link = read_u32(&data[off + 40], info.little_endian);
            if (sh_type == 6 /* SHT_DYNAMIC */) {
                dyn_off = sh_offset;
                dyn_size = sh_size;
                dynstr_off = dyn_off; // будет уточнён по sh_link
                (void)sh_link;
            } else if (sh_type == 0x6ffffffe /* SHT_GNU_verneed */) {
                verneed_off = sh_offset;
                verneed_size = sh_size;
                verneed_link = static_cast<uint16_t>(sh_link);
            } else if (sh_type == 3 /* SHT_STRTAB */) {
                // Сохраняем все строковые таблицы: для .dynstr (обычно sh_link из SHT_DYNAMIC)
            }
        }

        // Уточнить dynstr по sh_link раздела SHT_DYNAMIC
        if (shoff != 0 && shnum > 0) {
            for (uint16_t i = 0; i < shnum; ++i) {
                uint64_t off = shoff + static_cast<uint64_t>(i) * shentsize;
                if (off + 64 > data.size()) break;
                uint32_t sh_type = read_u32(&data[off + 4], info.little_endian);
                if (sh_type == 6) {
                    uint32_t link = read_u32(&data[off + 40], info.little_endian);
                    uint64_t loff = shoff + static_cast<uint64_t>(link) * shentsize;
                    if (loff + 64 <= data.size()) {
                        dynstr_off = read_u64(&data[loff + 24], info.little_endian);
                        dynstr_size = read_u64(&data[loff + 32], info.little_endian);
                    }
                    break;
                }
            }
        }

        // DT_NEEDED = 1
        if (dyn_off != 0 && dyn_size >= 16 && dynstr_off < data.size()) {
            for (uint64_t o = 0; o + 16 <= dyn_size; o += 16) {
                uint64_t pos = dyn_off + o;
                if (pos + 16 > data.size()) break;
                int64_t tag = static_cast<int64_t>(read_u64(&data[pos], info.little_endian));
                uint64_t val = read_u64(&data[pos + 8], info.little_endian);
                if (tag == 0) break;
                if (tag == 1 && val < dynstr_size) {
                    std::string s = read_cstr(dynstr_off + val);
                    if (!s.empty()) info.needed.push_back(std::move(s));
                }
            }
        }

        // .gnu.version_r (SHT_GNU_verneed) — извлечение GLIBC_X.Y
        if (verneed_off != 0 && verneed_size >= 16 && verneed_link < shnum &&
            verneed_off + verneed_size <= data.size()) {
            uint64_t link_off = shoff + static_cast<uint64_t>(verneed_link) * shentsize;
            uint64_t str_off = (link_off + 64 <= data.size())
                                   ? read_u64(&data[link_off + 24], info.little_endian)
                                   : dynstr_off;
            uint64_t cur = verneed_off;
            const uint64_t end_off = verneed_off + verneed_size;
            while (cur + 16 <= end_off) {
                uint16_t vn_cnt = read_u16(&data[cur + 2], info.little_endian);
                uint32_t vn_aux = read_u32(&data[cur + 8], info.little_endian);
                uint32_t vn_next = read_u32(&data[cur + 12], info.little_endian);
                uint64_t aux = cur + vn_aux;
                for (uint16_t j = 0; j < vn_cnt; ++j) {
                    if (aux + 16 > data.size()) break;
                    uint32_t vna_name = read_u32(&data[aux + 8], info.little_endian);
                    uint32_t vna_next = read_u32(&data[aux + 12], info.little_endian);
                    std::string name = read_cstr(str_off + vna_name);
                    // Проверяем префикс "GLIBC_"
                    if (name.size() > 6 && name.compare(0, 6, "GLIBC_") == 0) {
                        auto ver_part = std::string_view(name).substr(6);
                        uint16_t maj = 0, min = 0;
                        if (parse_glibc_ver_filename(ver_part, maj, min)) {
                            LibcVersion v{maj, min};
                            if (!info.max_glibc || v > *info.max_glibc) {
                                info.max_glibc = v;
                            }
                        }
                    }
                    if (vna_next == 0) break;
                    aux += vna_next;
                }
                if (vn_next == 0) break;
                cur += vn_next;
            }
        }
    } else {
        // 32-битный ELF
        if (data.size() < 52) return info;
        uint32_t phoff = read_u32(&data[28], info.little_endian);
        uint16_t phentsize = read_u16(&data[42], info.little_endian);
        uint16_t phnum = read_u16(&data[44], info.little_endian);
        for (uint16_t i = 0; i < phnum; ++i) {
            uint64_t off = phoff + static_cast<uint64_t>(i) * phentsize;
            if (off + 32 > data.size()) break;
            uint32_t p_type = read_u32(&data[off], info.little_endian);
            if (p_type == 3) {
                uint32_t p_offset = read_u32(&data[off + 4], info.little_endian);
                uint32_t p_filesz = read_u32(&data[off + 16], info.little_endian);
                if (p_offset < data.size() && p_filesz > 0) {
                    size_t len = static_cast<size_t>(
                        std::min<uint32_t>(p_filesz, static_cast<uint32_t>(data.size() - p_offset)));
                    while (len > 0 && data[p_offset + len - 1] == 0) --len;
                    info.interpreter.emplace(
                        reinterpret_cast<const char*>(data.data() + p_offset), len);
                }
            }
        }
    }

    info.valid = true;
    return info;
}

bool read_file_bytes(const std::filesystem::path& path, std::vector<uint8_t>& out) {
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs) return false;
    auto sz = ifs.tellg();
    if (sz <= 0) return false;
    out.resize(static_cast<size_t>(sz));
    ifs.seekg(0, std::ios::beg);
    ifs.read(reinterpret_cast<char*>(out.data()), sz);
    return static_cast<bool>(ifs);
}

} // namespace

SharedLibrary::SharedLibrary(std::filesystem::path path) : path_(std::move(path)) {
    std::vector<uint8_t> bytes;
    if (!read_file_bytes(path_, bytes)) return;
    ElfInfo info = parse_elf_bytes(bytes);
    valid_ = info.valid;
    is_64bit_ = info.is_64;
    interpreter_ = info.interpreter;
    needed_libraries_ = info.needed;
}

std::optional<LibcVersion> glibc_version(const std::filesystem::path& executable) {
    std::vector<uint8_t> bytes;
    if (!read_file_bytes(executable, bytes)) return std::nullopt;
    ElfInfo info = parse_elf_bytes(bytes);
    if (!info.valid) return std::nullopt;
    return info.max_glibc;
}

std::optional<LibcVersion> musl_version(const std::filesystem::path& executable) {
    SharedLibrary lib(executable);
    if (!lib.is_elf() || !lib.interpreter()) return std::nullopt;
    // Если интерпретатор указывает на musl-загрузчик, пытаемся определить версию:
    // сначала разбор имени или запуск ld-musl с пустыми аргументами (как в апстриме)
#ifdef __unix__
    const std::string& interp = *lib.interpreter();
    if (interp.find("musl") != std::string::npos) {
        // Безопасный запуск без shell-интерполяции через pipe
        // ld-musl-*.so.1 без аргументов печатает версию в stderr и завершается
        int pipefd[2];
        if (pipe(pipefd) == 0) {
            pid_t pid = fork();
            if (pid == 0) {
                close(pipefd[0]);
                dup2(pipefd[1], STDERR_FILENO);
                dup2(pipefd[1], STDOUT_FILENO);
                close(pipefd[1]);
                char* const argv[] = {const_cast<char*>(interp.c_str()), nullptr};
                execv(interp.c_str(), argv);
                _exit(127);
            } else if (pid > 0) {
                close(pipefd[1]);
                std::string out;
                char buf[256];
                ssize_t n = 0;
                while ((n = read(pipefd[0], buf, sizeof(buf))) > 0) {
                    out.append(buf, static_cast<size_t>(n));
                }
                close(pipefd[0]);
                int status = 0;
                waitpid(pid, &status, 0);
                if (auto ver = parse_musl_ld_output(out)) {
                    return ver;
                }
            }
        }
    }
#endif
    return std::nullopt;
}

std::variant<std::optional<Os>, PlatformError> detect_libc_for_executable(
    const std::filesystem::path& executable) {
    // 1. Разбираем ELF бинарника
    std::vector<uint8_t> bytes;
    if (!read_file_bytes(executable, bytes)) {
        return std::variant<std::optional<Os>, PlatformError>(
            std::in_place_type<std::optional<Os>>, std::nullopt);
    }
    ElfInfo info = parse_elf_bytes(bytes);
    if (!info.valid) {
        return std::variant<std::optional<Os>, PlatformError>(
            std::in_place_type<std::optional<Os>>, std::nullopt);
    }

    // 2. Если интерпретатор — musl, пробуем определить версию musl
    if (info.interpreter && info.interpreter->find("musl") != std::string::npos) {
        if (auto mv = musl_version(executable)) {
            return std::variant<std::optional<Os>, PlatformError>(
                std::in_place_type<std::optional<Os>>, Os::musllinux(mv->major, mv->minor));
        }
        return std::variant<std::optional<Os>, PlatformError>(
            std::in_place_type<std::optional<Os>>, Os::musllinux(1, 2));
    }

    // 3. Если есть .gnu.version_r с GLIBC_X.Y — это manylinux
    if (info.max_glibc) {
        return std::variant<std::optional<Os>, PlatformError>(
            std::in_place_type<std::optional<Os>>, Os::manylinux(info.max_glibc->major, info.max_glibc->minor));
    }

    // 4. Fallback: проверка имени интерпретатора на ld-linux
    if (info.interpreter && info.interpreter->find("ld-linux") != std::string::npos) {
        return std::variant<std::optional<Os>, PlatformError>(
            std::in_place_type<std::optional<Os>>, Os::manylinux(2, 17));
    }

    return std::variant<std::optional<Os>, PlatformError>(
        std::in_place_type<std::optional<Os>>, std::nullopt);
}

} // namespace yv::tags

// ============================================================================
// Обратно совместимый API yv::PlatformTags
// ============================================================================

namespace yv {

std::vector<std::string> PlatformTags::current() {
    std::vector<std::string> tags;
    auto platform = tags::Platform::current();
    auto res = tags::compatible_platform_tags(platform);
    if (auto* vec = std::get_if<std::vector<tags::PlatformTag>>(&res)) {
        tags.reserve(vec->size() + 2);
        for (const auto& pt : *vec) {
            tags.push_back(pt.to_string());
        }
    }
    tags.push_back("py3-none-any");
    tags.push_back("py2.py3-none-any");
    return tags;
}

bool PlatformTags::compatible(const std::string& filename, const std::vector<std::string>& tags) {
    for (const auto& t : tags) {
        if (filename.find(t) != std::string::npos) return true;
    }
    return filename.find("-none-any") != std::string::npos;
}

std::vector<std::string> PlatformTags::from_filename(const std::string& filename) {
    std::vector<std::string> result;
    auto whl_pos = filename.rfind(".whl");
    if (whl_pos == std::string::npos) return result;
    auto base = filename.substr(0, whl_pos);
    std::vector<std::string> parts;
    std::istringstream iss(base);
    std::string p;
    while (std::getline(iss, p, '-')) parts.push_back(p);
    if (parts.size() >= 3) {
        result.push_back(parts[parts.size() - 3]);
        result.push_back(parts[parts.size() - 2]);
        result.push_back(parts[parts.size() - 1]);
    }
    return result;
}

std::string PlatformTags::python_tag() { return "py3"; }
std::string PlatformTags::abi_tag() { return "none"; }

std::vector<std::string> PlatformTags::manylinux_tags() {
    std::vector<std::string> result;
    auto platform = tags::Platform::current();
    if (platform.os().kind == tags::Os::Kind::Manylinux) {
        auto res = tags::compatible_platform_tags(platform);
        if (auto* vec = std::get_if<std::vector<tags::PlatformTag>>(&res)) {
            for (const auto& pt : *vec) {
                if (pt.is_manylinux()) result.push_back(pt.to_string());
            }
        }
    }
    if (result.empty()) {
        return {"manylinux_2_17_x86_64", "manylinux2014_x86_64", "manylinux1_x86_64"};
    }
    return result;
}

std::vector<std::string> PlatformTags::macos_tags() {
    std::vector<std::string> result;
    auto platform = tags::Platform::current();
    if (platform.os().kind == tags::Os::Kind::Macos) {
        auto res = tags::compatible_platform_tags(platform);
        if (auto* vec = std::get_if<std::vector<tags::PlatformTag>>(&res)) {
            for (const auto& pt : *vec) {
                result.push_back(pt.to_string());
            }
        }
    }
    if (result.empty()) {
        return {"macosx_10_9_x86_64", "macosx_11_0_arm64"};
    }
    return result;
}

std::vector<std::string> PlatformTags::windows_tags() {
    std::vector<std::string> result;
    auto platform = tags::Platform::current();
    if (platform.os().kind == tags::Os::Kind::Windows) {
        auto res = tags::compatible_platform_tags(platform);
        if (auto* vec = std::get_if<std::vector<tags::PlatformTag>>(&res)) {
            for (const auto& pt : *vec) {
                result.push_back(pt.to_string());
            }
        }
    }
    if (result.empty()) {
        return {"win_amd64", "win32"};
    }
    return result;
}

bool PlatformTags::is_universal(const std::string& tag) {
    return tag == "py3-none-any" || tag == "py2.py3-none-any";
}

} // namespace yv
