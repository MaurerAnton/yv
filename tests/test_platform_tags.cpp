#include "yv/platform_tags.hpp"
#include "yv/platform.hpp"

#include <algorithm>
#include <cassert>
#include <iostream>
#include <string>
#include <vector>

using namespace yv;

// ============================================================================
// Обратно совместимые тесты старого фасада yv::PlatformTags
// ============================================================================

void test_current_tags_not_empty() {
    auto tags = PlatformTags::current();
    assert(!tags.empty());
    assert(tags.size() > 3);
    std::cout << "  PASS: current tags have " << tags.size() << " entries" << std::endl;
}

void test_universal_tag() {
    assert(PlatformTags::is_universal("py3-none-any"));
    assert(PlatformTags::is_universal("py2.py3-none-any"));
    assert(!PlatformTags::is_universal("cp310-cp310-manylinux_x86_64"));
    std::cout << "  PASS: universal tag detection" << std::endl;
}

void test_compatible_wheel() {
    auto tags = PlatformTags::current();
    assert(PlatformTags::compatible("numpy-1.26.0-py3-none-any.whl", tags));
    assert(PlatformTags::compatible("scipy-1.11.0-py3-none-manylinux_x86_64.whl", tags));
    assert(!PlatformTags::compatible("pkg-1.0-cp310-cp310-win_amd64.whl", {"linux_x86_64"}));
    std::cout << "  PASS: wheel compatibility" << std::endl;
}

void test_parse_wheel_tags() {
    auto tags = PlatformTags::from_filename("pkg-1.0.0-cp310-cp310-manylinux_x86_64.whl");
    assert(tags.size() == 3);
    assert(tags[0] == "cp310");
    assert(tags[1] == "cp310");
    assert(tags[2] == "manylinux_x86_64");
    std::cout << "  PASS: parse wheel tags" << std::endl;
}

void test_python_tag() {
    assert(PlatformTags::python_tag() == "py3");
    std::cout << "  PASS: python tag" << std::endl;
}

void test_abi_tag() {
    assert(PlatformTags::abi_tag() == "none");
    std::cout << "  PASS: abi tag" << std::endl;
}

void test_manylinux_tags() {
    auto tags = PlatformTags::manylinux_tags();
    assert(!tags.empty());
    std::cout << "  PASS: manylinux tags" << std::endl;
}

void test_macos_tags() {
    auto tags = PlatformTags::macos_tags();
    assert(!tags.empty());
    std::cout << "  PASS: macOS tags" << std::endl;
}

void test_windows_tags() {
    auto tags = PlatformTags::windows_tags();
    assert(!tags.empty());
    std::cout << "  PASS: Windows tags" << std::endl;
}

// ============================================================================
// Тесты yv::tags::LibcVersion
// ============================================================================

void test_libc_version() {
    using namespace yv::tags;
    auto v = LibcVersion::parse("2.31");
    assert(std::holds_alternative<LibcVersion>(v));
    auto ver = std::get<LibcVersion>(v);
    assert(ver.major == 2 && ver.minor == 31);
    assert(ver.to_string() == "2.31");
    assert((ver > LibcVersion{2, 9}));
    assert((ver < LibcVersion{3, 0}));

    for (const char* bad : {"", "2", "2.", ".31", "2.31.0", ">=2.31", "+2.31", "2.-1", "2.65536"}) {
        auto r = LibcVersion::parse(bad);
        assert(std::holds_alternative<std::string>(r));
    }
    std::cout << "  PASS: LibcVersion parsing & ordering" << std::endl;
}

// ============================================================================
// Тесты yv::tags::LanguageTag и AbiTag
// ============================================================================

void test_language_tag() {
    using namespace yv::tags;
    assert(LanguageTag::parse_or_throw("none") == LanguageTag::none());
    assert(LanguageTag::none().to_string() == "none");

    auto py3 = LanguageTag::parse_or_throw("py3");
    assert(py3.kind == LanguageKind::Python && py3.major == 3 && !py3.minor.has_value());
    assert(py3.to_string() == "py3");

    auto py39 = LanguageTag::parse_or_throw("py39");
    assert(py39.kind == LanguageKind::Python && py39.major == 3 && py39.minor == 9);
    assert(py39.to_string() == "py39");

    auto cp39 = LanguageTag::parse_or_throw("cp39");
    assert(cp39.kind == LanguageKind::CPython && cp39.major == 3 && cp39.minor == 9);
    assert(cp39.to_string() == "cp39");

    auto cp3 = LanguageTag::parse_or_throw("cp3");
    assert(cp3.kind == LanguageKind::CPythonMajor && cp3.major == 3);
    assert(cp3.to_string() == "cp3");

    auto pp39 = LanguageTag::parse_or_throw("pp39");
    assert(pp39.kind == LanguageKind::PyPy && pp39.to_string() == "pp39");

    auto graal = LanguageTag::parse_or_throw("graalpy310");
    assert(graal.kind == LanguageKind::GraalPy && graal.to_string() == "graalpy310");

    auto pyston = LanguageTag::parse_or_throw("pyston38");
    assert(pyston.kind == LanguageKind::Pyston && pyston.to_string() == "pyston38");

    // Ошибочные формы
    assert(std::holds_alternative<std::string>(LanguageTag::parse("py")));
    assert(std::holds_alternative<std::string>(LanguageTag::parse("pyX")));
    assert(std::holds_alternative<std::string>(LanguageTag::parse("py3X")));
    assert(std::holds_alternative<std::string>(LanguageTag::parse("cp")));
    assert(std::holds_alternative<std::string>(LanguageTag::parse("unknown")));
    assert(std::holds_alternative<std::string>(LanguageTag::parse("")));

    std::cout << "  PASS: LanguageTag parsing" << std::endl;
}

void test_abi_tag_parsing() {
    using namespace yv::tags;
    assert(AbiTag::parse_or_throw("none") == AbiTag::none());
    assert(AbiTag::none().to_string() == "none");

    assert(AbiTag::parse_or_throw("abi3") == AbiTag::abi3());
    assert(AbiTag::abi3().is_stable_abi());

    assert(AbiTag::parse_or_throw("abi3t") == AbiTag::abi3t());
    assert(AbiTag::abi3t().is_stable_abi());
    assert(AbiTag::abi3t().pretty() == std::optional<std::string>("stable ABI for free-threaded CPython"));

    auto cp39 = AbiTag::parse_or_throw("cp39");
    assert(cp39.to_string() == "cp39");
    assert(cp39.pretty() == std::optional<std::string>("CPython 3.9"));

    auto cp37m = AbiTag::parse_or_throw("cp37m");
    assert(cp37m.to_string() == "cp37m");
    assert(cp37m.variant.contains(CPythonAbiVariants::Pymalloc));

    auto cp313t = AbiTag::parse_or_throw("cp313t");
    assert(cp313t.to_string() == "cp313t");
    assert(cp313t.variant.contains(CPythonAbiVariants::Freethreading));
    assert(cp313t.pretty() == std::optional<std::string>("free-threaded CPython 3.13"));

    auto cp314td = AbiTag::parse_or_throw("cp314td");
    assert(cp314td.to_string() == "cp314td");
    assert(cp314td.pretty() == std::optional<std::string>("free-threaded CPython 3.14"));

    auto pypy39 = AbiTag::parse_or_throw("pypy39_pp73");
    assert(pypy39.to_string() == "pypy39_pp73");
    auto pypy73 = AbiTag::parse_or_throw("pypy_73");
    assert(pypy73.to_string() == "pypy_73");

    auto graalpy = AbiTag::parse_or_throw("graalpy240_310_native");
    assert(graalpy.to_string() == "graalpy240_310_native");

    auto pyston = AbiTag::parse_or_throw("pyston_23_x86_64_linux_gnu");
    assert(pyston.to_string() == "pyston_23_x86_64_linux_gnu");

    // Ошибочные формы
    assert(std::holds_alternative<std::string>(AbiTag::parse("cpXY")));
    {
        auto err = AbiTag::parse("cp39y");
        assert(std::holds_alternative<std::string>(err));
        assert(std::get<std::string>(err) == "Unknown suffix `y` in CPython ABI tag: cp39y");
    }
    {
        auto err = AbiTag::parse("cp39dd");
        assert(std::holds_alternative<std::string>(err));
        assert(std::get<std::string>(err) == "Duplicate suffix `d` in CPython ABI tag: cp39dd");
    }
    assert(std::holds_alternative<std::string>(AbiTag::parse("pypy39")));
    assert(std::holds_alternative<std::string>(AbiTag::parse("pypy39_73")));
    assert(std::holds_alternative<std::string>(AbiTag::parse("graalpy310_240")));
    assert(std::holds_alternative<std::string>(AbiTag::parse("pyston23_x86_64_linux_gnu")));
    assert(std::holds_alternative<std::string>(AbiTag::parse("unknown")));

    std::cout << "  PASS: AbiTag parsing" << std::endl;
}

// ============================================================================
// Тесты yv::tags::PlatformTag
// ============================================================================

void test_platform_tag_parse() {
    using namespace yv::tags;
    assert(PlatformTag::parse_or_throw("any").to_string() == "any");
    assert(PlatformTag::parse_or_throw("win32").to_string() == "win32");
    assert(PlatformTag::parse_or_throw("win_amd64").to_string() == "win_amd64");
    assert(PlatformTag::parse_or_throw("win_arm64").to_string() == "win_arm64");

    auto ml = PlatformTag::parse_or_throw("manylinux_2_24_x86_64");
    assert(ml == PlatformTag::manylinux(2, 24, Arch::X86_64));
    assert(ml.to_string() == "manylinux_2_24_x86_64");
    assert(ml.is_manylinux() && ml.is_linux() && ml.is_x86_64());

    assert(PlatformTag::parse_or_throw("manylinux1_x86_64") == PlatformTag::manylinux1(Arch::X86_64));
    assert(PlatformTag::parse_or_throw("manylinux2010_x86_64") == PlatformTag::manylinux2010(Arch::X86_64));
    assert(PlatformTag::parse_or_throw("manylinux2014_aarch64") == PlatformTag::manylinux2014(Arch::Aarch64));
    assert(PlatformTag::parse_or_throw("linux_x86_64") == PlatformTag::linux(Arch::X86_64));
    assert(PlatformTag::parse_or_throw("musllinux_1_2_x86_64") == PlatformTag::musllinux(1, 2, Arch::X86_64));
    assert(PlatformTag::parse_or_throw("macosx_11_0_universal2") ==
           PlatformTag::macos(11, 0, BinaryFormat::Universal2));
    assert(PlatformTag::parse_or_throw("macosx_11_0_arm64").is_arm());
    assert(PlatformTag::parse_or_throw("manylinux_2_17_x86_64").is_x86_64());
    assert(!PlatformTag::parse_or_throw("manylinux_2_17_x86_64").is_x86());
    assert(PlatformTag::parse_or_throw("manylinux_2_17_i686").is_x86());
    assert(PlatformTag::parse_or_throw("win32").is_x86());
    assert(PlatformTag::parse_or_throw("win_amd64").is_x86_64());
    assert(PlatformTag::parse_or_throw("win_arm64").is_arm());

    // BSD / Solaris / Illumos / Pyodide / Android / iOS
    assert(PlatformTag::parse_or_throw("freebsd_13_14_x86_64").to_string() == "freebsd_13_14_x86_64");
    assert(PlatformTag::parse_or_throw("illumos_5_11_x86_64").to_string() == "illumos_5_11_x86_64");
    assert(PlatformTag::parse_or_throw("solaris_11_4_x86_64_64bit").to_string() == "solaris_11_4_x86_64_64bit");
    assert(PlatformTag::parse_or_throw("pyodide_2024_0_wasm32").to_string() == "pyodide_2024_0_wasm32");
    assert(PlatformTag::parse_or_throw("pyemscripten_2026_0_wasm32").to_string() == "pyemscripten_2026_0_wasm32");
    assert(PlatformTag::parse_or_throw("android_21_arm64_v8a") == PlatformTag::android(21, AndroidAbi::Arm64V8a));
    assert(PlatformTag::parse_or_throw("ios_13_0_arm64_iphoneos").to_string() == "ios_13_0_arm64_iphoneos");

    // Ошибочные формы
    assert(std::holds_alternative<std::string>(PlatformTag::parse("manylinux_x_24_x86_64")));
    assert(std::holds_alternative<std::string>(PlatformTag::parse("manylinux_2_x_x86_64")));
    assert(std::holds_alternative<std::string>(PlatformTag::parse("manylinux_2_24_invalid")));
    assert(std::holds_alternative<std::string>(PlatformTag::parse("musllinux_1_2_invalid")));
    assert(std::holds_alternative<std::string>(PlatformTag::parse("macosx_11_0_invalid")));
    assert(std::holds_alternative<std::string>(PlatformTag::parse("android_X_arm64_v8a")));
    assert(std::holds_alternative<std::string>(PlatformTag::parse("android_21_aarch64")));
    assert(std::holds_alternative<std::string>(PlatformTag::parse("freebsd_13_x86/64")));
    assert(std::holds_alternative<std::string>(PlatformTag::parse("freebsd_13.14_x86_64")));
    assert(std::holds_alternative<std::string>(PlatformTag::parse("solaris_11_4_x86_64")));
    assert(std::holds_alternative<std::string>(PlatformTag::parse("pyodide_2024_0_wasm64")));
    assert(std::holds_alternative<std::string>(PlatformTag::parse("ios_13_0_invalid_iphoneos")));
    assert(std::holds_alternative<std::string>(PlatformTag::parse("unknown")));
    assert(std::holds_alternative<std::string>(PlatformTag::parse("")));

    std::cout << "  PASS: PlatformTag parsing" << std::endl;
}

// ============================================================================
// Тесты compatible_platform_tags (manylinux1/2010/2014/PEP600, musllinux, macOS, Windows, BSD, Android, iOS)
// ============================================================================

void test_platform_tags_manylinux() {
    using namespace yv::tags;
    auto res = compatible_platform_tags(Platform(Os::manylinux(2, 20), Arch::X86_64));
    assert(std::holds_alternative<std::vector<PlatformTag>>(res));
    auto& tags = std::get<std::vector<PlatformTag>>(res);
    std::vector<std::string> names;
    for (const auto& t : tags) names.push_back(t.to_string());

    std::vector<std::string> expected = {
        "manylinux_2_20_x86_64", "manylinux_2_19_x86_64", "manylinux_2_18_x86_64",
        "manylinux_2_17_x86_64", "manylinux2014_x86_64",
        "manylinux_2_16_x86_64", "manylinux_2_15_x86_64", "manylinux_2_14_x86_64",
        "manylinux_2_13_x86_64", "manylinux_2_12_x86_64", "manylinux2010_x86_64",
        "manylinux_2_11_x86_64", "manylinux_2_10_x86_64", "manylinux_2_9_x86_64",
        "manylinux_2_8_x86_64", "manylinux_2_7_x86_64", "manylinux_2_6_x86_64",
        "manylinux_2_5_x86_64", "manylinux1_x86_64",
        "linux_x86_64",
    };
    assert(names == expected);
    std::cout << "  PASS: manylinux PEP 600 & legacy tag ordering" << std::endl;
}

void test_platform_tags_musllinux() {
    using namespace yv::tags;
    auto res = compatible_platform_tags(Platform(Os::musllinux(1, 2), Arch::X86_64));
    auto& tags = std::get<std::vector<PlatformTag>>(res);
    std::vector<std::string> names;
    for (const auto& t : tags) names.push_back(t.to_string());
    std::vector<std::string> expected = {
        "musllinux_1_2_x86_64", "musllinux_1_1_x86_64", "musllinux_1_0_x86_64", "linux_x86_64",
    };
    assert(names == expected);
    std::cout << "  PASS: musllinux tag ordering" << std::endl;
}

void test_platform_tags_macos() {
    using namespace yv::tags;
    // macOS 14.0 на aarch64
    auto res = compatible_platform_tags(Platform(Os::macos(14, 0), Arch::Aarch64));
    auto& tags = std::get<std::vector<PlatformTag>>(res);
    std::vector<std::string> names;
    for (const auto& t : tags) names.push_back(t.to_string());
    assert(names.front() == "macosx_14_0_arm64");
    assert(names[1] == "macosx_14_0_universal2");
    assert(names[2] == "macosx_13_0_arm64");
    assert(names[3] == "macosx_13_0_universal2");
    assert(names[4] == "macosx_12_0_arm64");
    assert(names[6] == "macosx_11_0_arm64");
    assert(names[8] == "macosx_10_16_universal2");
    assert(names.back() == "macosx_10_4_universal2");

    // macOS 10.6 на x86_64
    auto res2 = compatible_platform_tags(Platform(Os::macos(10, 6), Arch::X86_64));
    auto& tags2 = std::get<std::vector<PlatformTag>>(res2);
    assert(tags2.front().to_string() == "macosx_10_6_x86_64");
    assert(tags2[1].to_string() == "macosx_10_6_intel");
    assert(tags2[2].to_string() == "macosx_10_6_fat64");
    assert(tags2[3].to_string() == "macosx_10_6_fat32");
    assert(tags2[4].to_string() == "macosx_10_6_universal2");
    assert(tags2[5].to_string() == "macosx_10_6_universal");
    assert(tags2.back().to_string() == "macosx_10_4_universal");
    assert(tags2.size() == 18); // 3 версии (10.6, 10.5, 10.4) * 6 форматов

    // Неподдерживаемая версия (macOS 9)
    auto bad = compatible_platform_tags(Platform(Os::macos(9, 0), Arch::X86_64));
    assert(std::holds_alternative<PlatformError>(bad));
    std::cout << "  PASS: macOS universal2/arm64/x86_64 tag ordering" << std::endl;
}

void test_platform_tags_windows_bsd_android_ios() {
    using namespace yv::tags;
    assert(std::get<std::vector<PlatformTag>>(
               compatible_platform_tags(Platform(Os::windows(), Arch::X86)))[0].to_string() == "win32");
    assert(std::get<std::vector<PlatformTag>>(
               compatible_platform_tags(Platform(Os::windows(), Arch::X86_64)))[0].to_string() == "win_amd64");
    assert(std::get<std::vector<PlatformTag>>(
               compatible_platform_tags(Platform(Os::windows(), Arch::Aarch64)))[0].to_string() == "win_arm64");

    // BSD (проверка нормализации регистра и machine)
    {
        auto t = std::get<std::vector<PlatformTag>>(
            compatible_platform_tags(Platform(Os::net_bsd("11.0_STABLE"), Arch::X86_64)))[0];
        assert(t.to_string() == "netbsd_11_0_stable_amd64");
    }
    {
        auto t = std::get<std::vector<PlatformTag>>(
            compatible_platform_tags(Platform(Os::free_bsd("15.0-RELEASE-p13"), Arch::X86_64)))[0];
        assert(t.to_string() == "freebsd_15_0_release_p13_amd64");
    }
    {
        auto t = std::get<std::vector<PlatformTag>>(
            compatible_platform_tags(Platform(Os::open_bsd("7.9"), Arch::X86_64)))[0];
        assert(t.to_string() == "openbsd_7_9_amd64");
    }
    {
        auto t = std::get<std::vector<PlatformTag>>(
            compatible_platform_tags(Platform(Os::dragonfly("6.4-RELEASE"), Arch::X86_64)))[0];
        assert(t.to_string() == "dragonfly_6_4_release_x86_64");
    }

    // Android
    assert(std::get<std::vector<PlatformTag>>(
               compatible_platform_tags(Platform(Os::android(14), Arch::Aarch64))).empty());
    {
        auto v = std::get<std::vector<PlatformTag>>(
            compatible_platform_tags(Platform(Os::android(20), Arch::Aarch64)));
        assert(v.size() == 5);
        assert(v[0].to_string() == "android_20_arm64_v8a");
        assert(v[4].to_string() == "android_16_arm64_v8a");
    }

    // iOS
    assert(std::get<std::vector<PlatformTag>>(
               compatible_platform_tags(Platform(Os::ios(11, 0, false), Arch::Aarch64))).empty());
    {
        auto v = std::get<std::vector<PlatformTag>>(
            compatible_platform_tags(Platform(Os::ios(12, 3, false), Arch::Aarch64)));
        assert(v.size() == 4);
        assert(v[0].to_string() == "ios_12_3_arm64_iphoneos");
        assert(v[3].to_string() == "ios_12_0_arm64_iphoneos");
    }

    // Pyodide / PyEmscripten
    {
        auto v = std::get<std::vector<PlatformTag>>(
            compatible_platform_tags(Platform(Os::pyodide(2025, 0), Arch::Wasm32)));
        assert(v.size() == 2);
        assert(v[0].to_string() == "pyemscripten_2025_0_wasm32");
        assert(v[1].to_string() == "pyodide_2025_0_wasm32");
    }
    std::cout << "  PASS: Windows/BSD/Android/iOS/Pyodide platform tags" << std::endl;
}

// ============================================================================
// Тесты Tags (приоритеты, manylinux_compatible, abi3, abi3t, debug, совместимость)
// ============================================================================

void test_tags_manylinux_incompatible() {
    using namespace yv::tags;
    auto res = Tags::from_env(
        Platform(Os::manylinux(2, 28), Arch::X86_64),
        {3, 9}, "cpython", {3, 9}, TagsOptions{false, false, false, false});
    assert(std::holds_alternative<Tags>(res));
    auto& tags = std::get<Tags>(res);
    std::string dumped = tags.to_string();
    assert(dumped.rfind("cp39-cp39-linux_x86_64\ncp39-abi3-linux_x86_64\n", 0) == 0);
    assert(dumped.find("manylinux_2_28_x86_64") == std::string::npos);
    assert(dumped.find("py3-none-any\n") != std::string::npos);
    std::cout << "  PASS: Tags manylinux_compatible=false" << std::endl;
}

void test_tags_manylinux_compatible_and_priority() {
    using namespace yv::tags;
    auto res = Tags::from_env(
        Platform(Os::manylinux(2, 28), Arch::X86_64),
        {3, 9}, "cpython", {3, 9}, TagsOptions{true, false, false, false});
    assert(std::holds_alternative<Tags>(res));
    auto& tags = std::get<Tags>(res);

    assert(tags.python_tag() == std::optional<LanguageTag>(LanguageTag::cpython(3, 9)));
    assert(tags.abi_tag() == std::optional<AbiTag>(AbiTag::cpython(3, 9)));
    assert(tags.platform_tag() == std::optional<PlatformTag>(PlatformTag::manylinux(2, 28, Arch::X86_64)));

    // Приоритеты: более новая glibc/более специфичный тег выше
    std::vector<LanguageTag> pt = {LanguageTag::cpython(3, 9)};
    std::vector<AbiTag> at = {AbiTag::cpython(3, 9)};
    std::vector<PlatformTag> ml28 = {PlatformTag::manylinux(2, 28, Arch::X86_64)};
    std::vector<PlatformTag> ml17 = {PlatformTag::manylinux(2, 17, Arch::X86_64)};
    std::vector<PlatformTag> ml2014 = {PlatformTag::manylinux2014(Arch::X86_64)};
    std::vector<PlatformTag> linux_t = {PlatformTag::linux(Arch::X86_64)};

    auto c28 = tags.compatibility(CompressedTags{pt, at, ml28});
    auto c17 = tags.compatibility(CompressedTags{pt, at, ml17});
    auto c2014 = tags.compatibility(CompressedTags{pt, at, ml2014});
    auto clinux = tags.compatibility(CompressedTags{pt, at, linux_t});

    assert(c28.is_compatible());
    assert(c17.is_compatible());
    assert(c2014.is_compatible());
    assert(clinux.is_compatible());
    assert(c28 > c17);
    assert(c17 > c2014); // manylinux_2_17 сразу перед manylinux2014
    assert(c2014 > clinux);

    // Несовместимость
    std::vector<PlatformTag> win = {PlatformTag::win_amd64()};
    auto cwin = tags.compatibility(CompressedTags{pt, at, win});
    assert(!cwin.is_compatible());
    assert(cwin.get_incompatible() == IncompatibleTag::Platform);

    std::vector<AbiTag> bad_abi = {AbiTag::cpython(3, 8)};
    auto cabi = tags.compatibility(CompressedTags{pt, bad_abi, ml28});
    assert(!cabi.is_compatible());
    std::cout << "  PASS: Tags manylinux_compatible=true & priority ordering" << std::endl;
}

void test_tags_freethreaded_and_abi3t() {
    using namespace yv::tags;
    auto res = Tags::from_env(
        Platform(Os::manylinux(2, 28), Arch::X86_64),
        {3, 15}, "cpython", {3, 15}, TagsOptions{false, true, false, false});
    assert(std::holds_alternative<Tags>(res));
    auto& tags = std::get<Tags>(res);
    assert(tags.is_freethreaded());

    std::string dumped = tags.to_string();
    assert(dumped.rfind("cp315-cp315t-linux_x86_64\ncp315-abi3t-linux_x86_64\ncp315-none-linux_x86_64\ncp314-abi3t-linux_x86_64\n", 0) == 0);

    // На free-threaded Python обычный CPython ABI и abi3 несовместимы
    {
        std::vector<LanguageTag> py = {LanguageTag::cpython(3, 15)};
        std::vector<AbiTag> abi_cp = {AbiTag::cpython(3, 15)};
        std::vector<AbiTag> abi_abi3 = {AbiTag::abi3()};
        std::vector<AbiTag> abi_abi3t = {AbiTag::abi3t()};
        std::vector<AbiTag> abi_t = {AbiTag::cpython(3, 15, CPythonAbiVariants(CPythonAbiVariants::Freethreading))};
        std::vector<AbiTag> abi_none = {AbiTag::none()};
        std::vector<PlatformTag> plat = {PlatformTag::linux(Arch::X86_64)};

        assert(tags.compatibility(CompressedTags{py, abi_cp, plat}).get_incompatible() ==
               IncompatibleTag::FreethreadedAbi);
        assert(tags.compatibility(CompressedTags{py, abi_abi3, plat}).get_incompatible() ==
               IncompatibleTag::FreethreadedAbi);
        assert(tags.compatibility(CompressedTags{py, abi_t, plat}).is_compatible());
        assert(tags.compatibility(CompressedTags{py, abi_abi3t, plat}).is_compatible());
        assert(tags.compatibility(CompressedTags{py, abi_none, plat}).is_compatible());
    }

    // Ошибка: не-CPython не может быть free-threaded
    auto bad = Tags::from_env(
        Platform(Os::manylinux(2, 28), Arch::X86_64),
        {3, 15}, "pypy", {3, 15}, TagsOptions{false, true, false, false});
    assert(std::holds_alternative<std::string>(bad));
    std::cout << "  PASS: Tags free-threaded cp315t & abi3t & incompatible reasons" << std::endl;
}

void test_tags_debug_cpython() {
    using namespace yv::tags;
    auto make_tags = [](bool debug_enabled) {
        auto r = Tags::from_env(
            Platform(Os::manylinux(2, 28), Arch::X86_64),
            {3, 14}, "cpython", {3, 14}, TagsOptions{true, false, debug_enabled, false});
        return std::get<Tags>(r);
    };
    std::vector<LanguageTag> py = {LanguageTag::cpython(3, 14)};
    std::vector<AbiTag> abi_d = {AbiTag::cpython(3, 14, CPythonAbiVariants(CPythonAbiVariants::Debug))};
    std::vector<AbiTag> abi_nd = {AbiTag::cpython(3, 14)};
    std::vector<PlatformTag> plat = {PlatformTag::manylinux(2, 28, Arch::X86_64)};

    auto t_rel = make_tags(false);
    auto rel_d = t_rel.compatibility(CompressedTags{py, abi_d, plat});
    auto rel_nd = t_rel.compatibility(CompressedTags{py, abi_nd, plat});
    assert(!rel_d.is_compatible());
    assert(rel_nd.is_compatible());

    auto t_dbg = make_tags(true);
    auto dbg_d = t_dbg.compatibility(CompressedTags{py, abi_d, plat});
    auto dbg_nd = t_dbg.compatibility(CompressedTags{py, abi_nd, plat});
    assert(dbg_d.is_compatible());
    assert(dbg_nd.is_compatible());
    assert(dbg_d > dbg_nd); // debug-колесо предпочтительнее на debug-интерпретаторе
    std::cout << "  PASS: Tags debug CPython compatibility & priority" << std::endl;
}

void test_tags_macos_arm64() {
    using namespace yv::tags;
    auto res = Tags::from_env(
        Platform(Os::macos(14, 0), Arch::Aarch64),
        {3, 9}, "cpython", {3, 9}, TagsOptions{});
    assert(std::holds_alternative<Tags>(res));
    auto& tags = std::get<Tags>(res);
    std::string dumped = tags.to_string();
    assert(dumped.rfind("cp39-cp39-macosx_14_0_arm64\ncp39-cp39-macosx_14_0_universal2\ncp39-cp39-macosx_13_0_arm64\n", 0) == 0);
    // Совместимость с x86_64 на arm64 НЕ обеспечивается (в отличие от uv_platform::Platform::supports)
    std::vector<LanguageTag> py = {LanguageTag::cpython(3, 9)};
    std::vector<AbiTag> abi = {AbiTag::cpython(3, 9)};
    std::vector<PlatformTag> x86 = {PlatformTag::macos(11, 0, BinaryFormat::X86_64)};
    std::vector<PlatformTag> u2 = {PlatformTag::macos(10, 9, BinaryFormat::Universal2)};
    assert(!tags.compatibility(CompressedTags{py, abi, x86}).is_compatible());
    assert(tags.compatibility(CompressedTags{py, abi, u2}).is_compatible());
    std::cout << "  PASS: Tags macOS arm64 & universal2 compatibility" << std::endl;
}

void test_platform_parsing_and_triples() {
    using namespace yv::platform;
    // Базовая строка платформы и cargo-dist триплет
    auto p = std::get<Platform>(Platform::from_parts("linux", "x86_64", "gnu"));
    assert(p.to_string() == "linux-x86_64-gnu");
    assert(p.as_cargo_dist_triple() == "x86_64-unknown-linux-gnu");
    assert(p.target_triple() == "x86_64-unknown-linux-gnu");
    assert(p.python_download_triple() == "x86_64-unknown-linux-gnu");

    // Вариант архитектуры
    auto pv3 = std::get<Platform>(Platform::from_parts("linux", "x86_64_v3", "musl"));
    assert(pv3.arch.family == ArchFamily::X86_64 && pv3.arch.variant == ArchVariant::V3);
    assert(pv3.to_string() == "linux-x86_64_v3-musl");
    assert(pv3.as_cargo_dist_triple() == "x86_64_v3-unknown-linux-musl");

    // Вариант на неподдерживаемой архитектуре -> ошибка
    auto bad_var = Platform::from_parts("linux", "aarch64_v3", "gnu"); // aarch64_v3 не является вариантом (v3 - не цифра)
    assert(std::holds_alternative<Error>(bad_var));

    // ARMv7: нормализация gnu/musl -> gnueabihf/musleabihf
    assert(std::get<Platform>(Platform::from_parts("linux", "armv7", "gnueabihf"))
               .as_cargo_dist_triple() == "armv7-unknown-linux-gnueabihf");
    assert(std::get<Platform>(Platform::from_parts("linux", "armv7", "gnu"))
               .as_cargo_dist_triple() == "armv7-unknown-linux-gnueabihf");
    assert(std::get<Platform>(Platform::from_parts("linux", "armv7", "musl"))
               .as_cargo_dist_triple() == "armv7-unknown-linux-musleabihf");
    assert(std::get<Platform>(Platform::from_parts("linux", "armv7", "musleabi"))
               .as_cargo_dist_triple() == "armv7-unknown-linux-musleabi");

    // macOS / Windows / Riscv64
    auto mac = std::get<Platform>(Platform::parse("macos-aarch64-none"));
    assert(mac.as_cargo_dist_triple() == "aarch64-apple-darwin");
    auto win = std::get<Platform>(Platform::parse("windows-x86_64-none"));
    assert(win.as_cargo_dist_triple() == "x86_64-pc-windows-msvc");
    auto rv = std::get<Platform>(Platform::from_parts("linux", "riscv64", "gnu"));
    assert(rv.as_cargo_dist_triple() == "riscv64gc-unknown-linux-gnu");

    // Разбор стандартных target-триплетов
    auto tt1 = Platform::parse_target_triple("x86_64-unknown-linux-gnu");
    assert(std::holds_alternative<Platform>(tt1));
    assert(std::get<Platform>(tt1).to_string() == "linux-x86_64-gnu");

    auto tt2 = Platform::parse_target_triple("aarch64-apple-darwin");
    assert(std::holds_alternative<Platform>(tt2));
    assert(std::get<Platform>(tt2).to_string() == "macos-aarch64-none");

    auto tt3 = Platform::parse_target_triple("x86_64-pc-windows-msvc");
    assert(std::holds_alternative<Platform>(tt3));
    assert(std::get<Platform>(tt3).to_string() == "windows-x86_64-none");

    auto tt4 = Platform::parse_target_triple("x86_64-unknown-linux-musl");
    assert(std::holds_alternative<Platform>(tt4));
    assert(std::get<Platform>(tt4).to_string() == "linux-x86_64-musl");

    auto tt5 = Platform::parse_target_triple("armv7-unknown-linux-gnueabihf");
    assert(std::holds_alternative<Platform>(tt5));
    assert(std::get<Platform>(tt5).to_string() == "linux-armv7-gnueabihf");

    // Ошибки
    assert(std::holds_alternative<Error>(Platform::parse("linux-x86_64")));
    assert(std::holds_alternative<Error>(Platform::parse("linux-x86-64-gnu")));
    assert(std::holds_alternative<Error>(Platform::from_parts("invalid_os", "x86_64", "gnu")));
    assert(std::holds_alternative<Error>(Platform::from_parts("linux", "invalid_arch", "gnu")));
    assert(std::holds_alternative<Error>(Platform::from_parts("linux", "x86_64", "invalid_libc")));

    // Сортировка платформ и supports()
    auto linux = std::get<Platform>(Platform::parse("linux-x86_64-gnu"));
    auto macos = std::get<Platform>(Platform::parse("macos-x86_64-none"));
    auto windows = std::get<Platform>(Platform::parse("windows-x86_64-none"));
    assert(linux < macos && macos < windows);

    auto win_arm = std::get<Platform>(Platform::parse("windows-aarch64-none"));
    auto win_x64 = std::get<Platform>(Platform::parse("windows-x86_64-none"));
    assert(win_arm.supports(win_x64));
    assert(!win_x64.supports(win_arm));

    auto linux_musl = std::get<Platform>(Platform::parse("linux-x86_64-musl"));
    assert(!linux.supports(linux_musl));

    // Runtime detection from_env
    auto env_p = Platform::from_env();
    assert(std::holds_alternative<Platform>(env_p));
    const auto& ep = std::get<Platform>(env_p);
    assert(!ep.to_string().empty());
    assert(!ep.as_cargo_dist_triple().empty());

    std::cout << "  PASS: yv-platform arch/os/libc/triples/supports/runtime detection" << std::endl;
}

void test_host_and_cpu_helpers() {
    using namespace yv::platform;
    // /proc/cpuinfo features (паритет с cpuinfo.rs тестами)
    assert(has_hardware_float_features("half thumb fastmult vfp edsp neon vfpv3 tls vfpv4"));
    assert(has_hardware_float_features("fp asimd evtstrm aes pmull"));
    assert(!has_hardware_float_features("swp half thumb fastmult edsp"));
    assert(!has_hardware_float_features("asimd fphp asimdhp")); // fphp не должен совпадать с fp

    // Разбор ld.so --version (glibc) и musl ld
    std::string gnu_out =
        "ld.so (Ubuntu GLIBC 2.39-0ubuntu8.3) stable release version 2.39.\n"
        "Copyright (C) 2024 Free Software Foundation, Inc.\n";
    auto gv = glibc_ld_output_to_version(gnu_out);
    assert(gv.has_value() && gv->major == 2 && gv->minor == 39);

    std::string musl_out =
        "musl libc (x86_64)\n"
        "Version 1.2.4_git20230717\n"
        "Dynamic Program Loader\n";
    auto mv = musl_ld_output_to_version(musl_out);
    assert(mv.has_value() && mv->major == 1 && mv->minor == 2);

    // Разбор /etc/os-release
    auto os_rel = LinuxOsRelease::parse(
        "NAME=\"Ubuntu\"\n"
        "VERSION_ID=\"22.04\"\n"
        "VERSION_CODENAME=jammy\n"
        "ID=ubuntu\n");
    assert(os_rel.id.has_value() && os_rel.id->kind == LinuxDistributionId::Kind::Ubuntu);
    assert(os_rel.name == std::optional<std::string>("Ubuntu"));
    assert(os_rel.version_id == std::optional<std::string>("22.04"));
    assert(os_rel.version_codename == std::optional<std::string>("jammy"));

    auto os_rel_other = LinuxOsRelease::parse("ID='example'\n# comment\n\nNAME='Fedora Linux'\nVERSION_ID=40\n");
    assert(os_rel_other.id.has_value() && os_rel_other.id->kind == LinuxDistributionId::Kind::Other);
    assert(os_rel_other.id->raw == "example");
    assert(os_rel_other.name == std::optional<std::string>("Fedora Linux"));
    assert(os_rel_other.version_id == std::optional<std::string>("40"));
    assert(!os_rel_other.version_codename.has_value());

    // Платформенные кандидаты динамического загрузчика
    auto cands = dynamic_linker_candidates(Arch(ArchFamily::X86_64));
    assert(cands.has_value() && cands->size() == 2);
    assert((*cands)[0] == "/lib64/ld-linux-x86-64.so.2");
    assert((*cands)[1] == "/lib/ld-musl-x86_64.so.1");

    std::cout << "  PASS: host/os-release/cpuinfo/ld-output helpers" << std::endl;
}

int main() {
    std::cout << "=== Platform & Platform Tags Test Suite ===" << std::endl;
    test_current_tags_not_empty();
    test_universal_tag();
    test_compatible_wheel();
    test_parse_wheel_tags();
    test_python_tag();
    test_abi_tag();
    test_manylinux_tags();
    test_macos_tags();
    test_windows_tags();
    test_libc_version();
    test_language_tag();
    test_abi_tag_parsing();
    test_platform_tag_parse();
    test_platform_tags_manylinux();
    test_platform_tags_musllinux();
    test_platform_tags_macos();
    test_platform_tags_windows_bsd_android_ios();
    test_tags_manylinux_incompatible();
    test_tags_manylinux_compatible_and_priority();
    test_tags_freethreaded_and_abi3t();
    test_tags_debug_cpython();
    test_tags_macos_arm64();
    test_platform_parsing_and_triples();
    test_host_and_cpu_helpers();
    std::cout << "=== ALL TESTS PASSED ===" << std::endl;
    return 0;
}
