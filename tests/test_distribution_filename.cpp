#include "yv/platform_tags.hpp"
#include "yv/platform.hpp"
#include "yv/distribution_filename.hpp"

#include <cassert>
#include <iostream>
#include <string>
#include <vector>

using namespace yv;
using namespace yv::filename;

// ============================================================================
// Тесты BuildTag
// ============================================================================

void test_build_tag() {
    auto bt = BuildTag::parse_or_throw("0.editable");
    assert(bt.number == 0 && bt.suffix == std::optional<std::string>(".editable"));
    assert(bt.to_string() == "0.editable");

    auto bt2 = BuildTag::parse_or_throw("202206090410");
    assert(bt2.number == 202206090410ULL && !bt2.suffix.has_value());
    assert(bt2.to_string() == "202206090410");

    // Порядок PEP 427: (number, optional suffix)
    assert(BuildTag(1, std::nullopt) < BuildTag(1, std::optional<std::string>("abc")));
    assert(BuildTag(2, std::nullopt) > BuildTag(1, std::optional<std::string>("zzz")));

    // Ошибки
    assert(std::holds_alternative<BuildTagError>(BuildTag::parse("")));
    assert(std::holds_alternative<BuildTagError>(BuildTag::parse("abc")));
    for (const char* bad : {"1/../../target", "1..\\..\\target", "1target:stream", "1-target", "1 target"}) {
        auto r = BuildTag::parse(bad);
        assert(std::holds_alternative<BuildTagError>(r));
        assert(std::get<BuildTagError>(r).reason == BuildTagError::Kind::InvalidCharacters);
    }
    std::cout << "  PASS: BuildTag parsing & ordering" << std::endl;
}

// ============================================================================
// Тесты VariantLabel (PEP 825)
// ============================================================================

void test_variant_label() {
    auto vl = VariantLabel::parse_or_throw("x86_64_v3_openblas");
    assert(vl.to_string() == "x86_64_v3_openblas");
    assert(VariantLabel::parse_or_throw("cpu.v3").to_string() == "cpu.v3");
    assert(VariantLabel::parse_or_throw("36266d4d").to_string() == "36266d4d");

    assert(std::holds_alternative<InvalidVariantLabel>(VariantLabel::parse("")));
    assert(std::holds_alternative<InvalidVariantLabel>(VariantLabel::parse("CUDA")));
    assert(std::holds_alternative<InvalidVariantLabel>(VariantLabel::parse("cpu_!v3")));
    assert(std::holds_alternative<InvalidVariantLabel>(VariantLabel::parse("cpu_\xC3\x89")));
    std::cout << "  PASS: VariantLabel (PEP 825)" << std::endl;
}

// ============================================================================
// Тесты расширений дистрибутивов
// ============================================================================

void test_extensions() {
    auto check_src = [](const char* path, SourceDistExtension expected) {
        auto r = parse_source_dist_extension(std::string_view(path));
        assert(std::holds_alternative<SourceDistExtension>(r));
        assert(std::get<SourceDistExtension>(r) == expected);
    };
    check_src("foo-1.0.tar.gz", SourceDistExtension::TarGz);
    check_src("foo-1.0.TAR.GZ", SourceDistExtension::TarGz);
    check_src("foo-1.0.tar", SourceDistExtension::Tar);
    check_src("foo-1.0.tar.bz2", SourceDistExtension::TarBz2);
    check_src("foo-1.0.tar.lz", SourceDistExtension::TarLz);
    check_src("foo-1.0.tar.lzma", SourceDistExtension::TarLzma);
    check_src("foo-1.0.tar.xz", SourceDistExtension::TarXz);
    check_src("foo-1.0.tar.zst", SourceDistExtension::TarZst);
    check_src("foo-1.0.tbz", SourceDistExtension::Tbz);
    check_src("foo-1.0.tgz", SourceDistExtension::Tgz);
    check_src("foo-1.0.tlz", SourceDistExtension::Tlz);
    check_src("foo-1.0.txz", SourceDistExtension::Txz);
    check_src("foo-1.0.zip", SourceDistExtension::Zip);

    // .gz без .tar не считается sdist
    assert(std::holds_alternative<std::string>(parse_source_dist_extension(std::string_view("archive.gz"))));
    assert(std::holds_alternative<std::string>(parse_source_dist_extension(std::string_view("file.txt"))));

    // DistExtension::from_path
    auto d_whl = std::get<DistExtension>(DistExtension::from_path(std::string_view("pkg-1.0-py3-none-any.whl")));
    assert(d_whl.is_wheel() && d_whl.name() == "whl");
    auto d_src = std::get<DistExtension>(DistExtension::from_path(std::string_view("dir/pkg-1.0.tar.gz")));
    assert(d_src.is_source() && d_src.name() == "tar.gz");
    assert(std::holds_alternative<std::string>(DistExtension::from_path(std::string_view("0.1.0"))));
    assert(std::holds_alternative<std::string>(DistExtension::from_path(std::string_view(""))));

    // PEP 625
    assert(is_pep625_compliant(SourceDistExtension::TarGz));
    assert(is_pep625_compliant(SourceDistExtension::Zip));
    assert(!is_pep625_compliant(SourceDistExtension::Tgz));

    std::cout << "  PASS: DistExtension & SourceDistExtension" << std::endl;
}

// ============================================================================
// Тесты SourceDistFilename
// ============================================================================

void test_source_dist_filename() {
    PackageName foo("foo_lib");

    // Roundtrip для всех расширений sdist
    const std::vector<std::string> roundtrip_names = {
        "foo_lib-1.2.3.zip",
        "foo_lib-1.2.3a3.zip",
        "foo_lib-1.2.3.tar.gz",
        "foo_lib-1.2.3.tar.bz2",
        "foo_lib-1.2.3.tar.zst",
        "foo_lib-1.2.3.tar.xz",
        "foo_lib-1.2.3.tar.lz",
        "foo_lib-1.2.3.tar.lzma",
        "foo_lib-1.2.3.tar",
        "foo_lib-1.2.3.tgz",
        "foo_lib-1.2.3.tbz",
        "foo_lib-1.2.3.tlz",
        "foo_lib-1.2.3.txz",
    };
    for (const auto& name : roundtrip_names) {
        auto ext = std::get<SourceDistExtension>(parse_source_dist_extension(std::string_view(name)));
        auto res = SourceDistFilename::parse(name, ext, foo);
        assert(std::holds_alternative<SourceDistFilename>(res));
        assert(std::get<SourceDistFilename>(res).to_string() == name);
    }

    // Эпоха и локальная версия в sdist
    {
        auto res = SourceDistFilename::parse("foo_lib-1!2.3.4+local.1.tar.gz",
                                             SourceDistExtension::TarGz, foo);
        assert(std::holds_alternative<SourceDistFilename>(res));
        auto& sd = std::get<SourceDistFilename>(res);
        assert(sd.name.normalized() == "foo-lib");
        assert(sd.version.to_string() == "1!2.3.4+local.1");
    }

    // Нормализация разделителей в имени пакета
    for (const char* fname : {"foo-bar-1.2.3.zip", "foo_bar-1.2.3.zip",
                              "foo.bar-1.2.3.zip", "Foo.Bar-1.2.3.zip"}) {
        auto res = SourceDistFilename::parse(fname, SourceDistExtension::Zip, PackageName("foo-bar"));
        assert(std::holds_alternative<SourceDistFilename>(res));
        assert(std::get<SourceDistFilename>(res).name.normalized() == "foo-bar");
    }

    // Неоднозначное имя с дефисом: a-1-1.zip
    {
        auto res = SourceDistFilename::parse("a-1-1.zip", SourceDistExtension::Zip, PackageName("a-1"));
        assert(std::holds_alternative<SourceDistFilename>(res));
        auto& sd = std::get<SourceDistFilename>(res);
        assert(sd.name.normalized() == "a-1");
        assert(sd.version.to_string() == "1");
    }

    // Ошибки
    assert(std::holds_alternative<SourceDistFilenameError>(
        SourceDistFilename::parse("b-1.2.3.zip", SourceDistExtension::Zip, PackageName("a"))));
    assert(std::holds_alternative<SourceDistFilenameError>(
        SourceDistFilename::parse("aX1.2.3.zip", SourceDistExtension::Zip, PackageName("a"))));
    assert(std::holds_alternative<SourceDistFilenameError>(
        SourceDistFilename::parse("a-1.2.3-gamma.3.zip", SourceDistExtension::Zip, PackageName("a"))));
    assert(std::holds_alternative<SourceDistFilenameError>(
        SourceDistFilename::parse("foo.zip", SourceDistExtension::Zip, foo)));
    assert(std::holds_alternative<SourceDistFilenameError>(
        SourceDistFilename::parse("\xC3\xA9-1.zip", SourceDistExtension::TarGz, PackageName("a"))));

    // parse_normalized_filename
    {
        auto r = SourceDistFilename::parse_normalized_filename("my-pkg-1.2.3.tar.gz");
        assert(std::holds_alternative<SourceDistFilename>(r));
        assert(std::get<SourceDistFilename>(r).name.normalized() == "my-pkg");
        assert(std::get<SourceDistFilename>(r).version.to_string() == "1.2.3");
    }
    assert(std::holds_alternative<SourceDistFilenameError>(
        SourceDistFilename::parse_normalized_filename("nohyphen.tar.gz")));

    std::cout << "  PASS: SourceDistFilename parsing & roundtrips" << std::endl;
}

// ============================================================================
// Тесты EggInfoFilename
// ============================================================================

void test_egg_info_filename() {
    auto e1 = std::get<EggInfoFilename>(EggInfoFilename::parse("zstandard-0.22.0-py3.12-darwin.egg-info"));
    assert(e1.name.normalized() == "zstandard");
    assert(e1.version.has_value() && e1.version->to_string() == "0.22.0");

    auto e2 = std::get<EggInfoFilename>(EggInfoFilename::parse("zstandard-0.22.0-py3.12.egg-info"));
    assert(e2.name.normalized() == "zstandard" && e2.version->to_string() == "0.22.0");

    auto e3 = std::get<EggInfoFilename>(EggInfoFilename::parse("zstandard-0.22.0.egg-info"));
    assert(e3.name.normalized() == "zstandard" && e3.version->to_string() == "0.22.0");

    auto e4 = std::get<EggInfoFilename>(EggInfoFilename::parse("zstandard.egg-info"));
    assert(e4.name.normalized() == "zstandard" && !e4.version.has_value());

    assert(std::holds_alternative<EggInfoFilenameError>(EggInfoFilename::parse("foo.zip")));
    assert(std::holds_alternative<EggInfoFilenameError>(EggInfoFilename::parse("-1.0.egg-info")));
    assert(std::holds_alternative<EggInfoFilenameError>(EggInfoFilename::parse("foo-badver.egg-info")));
    std::cout << "  PASS: EggInfoFilename" << std::endl;
}

// ============================================================================
// Тесты WheelFilename
// ============================================================================

void test_wheel_filename_basic() {
    // Простой universal wheel
    auto w1 = std::get<WheelFilename>(WheelFilename::parse("foo-1.2.3-py3-none-any.whl"));
    assert(w1.name.normalized() == "foo");
    assert(w1.version.to_string() == "1.2.3");
    assert(w1.python_tags.size() == 1 && w1.python_tags[0] == yv::tags::LanguageTag::python(3));
    assert(w1.abi_tags.size() == 1 && w1.abi_tags[0] == yv::tags::AbiTag::none());
    assert(w1.platform_tags.size() == 1 && w1.platform_tags[0] == yv::tags::PlatformTag::any());
    assert(w1.is_pure_python());
    assert(w1.to_string() == "foo-1.2.3-py3-none-any.whl");
    assert(w1.build_tag() == std::nullopt);
    assert(w1.variant() == std::nullopt);

    // py2.py3-none-any
    auto w2 = std::get<WheelFilename>(WheelFilename::parse("django_allauth-0.51.0-py2.py3-none-any.whl"));
    assert(w2.python_tags.size() == 2);
    assert(w2.python_tags[0] == yv::tags::LanguageTag::python(2));
    assert(w2.python_tags[1] == yv::tags::LanguageTag::python(3));
    assert(w2.is_pure_python());
    assert(w2.to_string() == "django_allauth-0.51.0-py2.py3-none-any.whl");

    // Мульти-теги платформы
    auto w3 = std::get<WheelFilename>(WheelFilename::parse(
        "numpy-1.26.2-cp311-cp311-manylinux_2_17_x86_64.manylinux2014_x86_64.whl"));
    assert(w3.name.normalized() == "numpy");
    assert(w3.python_tags.size() == 1 && w3.python_tags[0] == yv::tags::LanguageTag::cpython(3, 11));
    assert(w3.abi_tags.size() == 1 && w3.abi_tags[0] == yv::tags::AbiTag::cpython(3, 11));
    assert(w3.platform_tags.size() == 2);
    assert(w3.platform_tags[0] == yv::tags::PlatformTag::manylinux(2, 17, yv::tags::Arch::X86_64));
    assert(w3.platform_tags[1] == yv::tags::PlatformTag::manylinux2014(yv::tags::Arch::X86_64));
    assert(!w3.is_pure_python());
    assert(w3.to_string() == "numpy-1.26.2-cp311-cp311-manylinux_2_17_x86_64.manylinux2014_x86_64.whl");

    // Build tag
    auto w4 = std::get<WheelFilename>(WheelFilename::parse("foo-1.2.3-202206090410-py3-none-any.whl"));
    assert(w4.build_tag().has_value());
    assert(w4.build_tag()->number == 202206090410ULL);
    assert(w4.to_string() == "foo-1.2.3-202206090410-py3-none-any.whl");

    std::cout << "  PASS: WheelFilename basic & multi-tag parsing" << std::endl;
}

void test_wheel_filename_pep825_and_freethreading() {
    // PEP 825 variant labels
    const std::vector<std::pair<std::string, std::string>> variants = {
        {"numpy-2.3.2-cp313-cp313t-musllinux_1_2_x86_64-x86_64_v3_openblas.whl", "x86_64_v3_openblas"},
        {"numpy-2.3.2-7-cp313-cp313t-musllinux_1_2_x86_64-x86_64_v3_openblas.whl", "x86_64_v3_openblas"},
        {"numpy-2.3.2-future99-none-any-null.whl", "null"},
        {"numpy-2.3.2-cp312.cp313-none-any-cpu.v3.whl", "cpu.v3"},
    };
    for (const auto& [fname, label] : variants) {
        auto res = WheelFilename::parse(fname);
        assert(std::holds_alternative<WheelFilename>(res));
        auto& w = std::get<WheelFilename>(res);
        assert(w.to_string() == fname);
        assert(w.variant().has_value() && w.variant()->to_string() == label);
    }

    // Ошибочные PEP 825 имена
    assert(std::holds_alternative<WheelFilenameError>(
        WheelFilename::parse("numpy-2.3.2-3py-none-any.whl")));
    assert(std::holds_alternative<WheelFilenameError>(
        WheelFilename::parse("numpy-2.3.2-7-3py-none-any-null.whl")));
    assert(std::holds_alternative<WheelFilenameError>(
        WheelFilename::parse("numpy-2.3.2-py3-none-any-.whl")));
    assert(std::holds_alternative<WheelFilenameError>(
        WheelFilename::parse("numpy-2.3.2-py3-none-any-CUDA.whl")));

    // Freethreading/debug комбинации
    for (const char* fname : {
             "correctionlib-2.8.0-cp314-cp314t-macosx_26_0_arm64.whl",
             "correctionlib-2.8.0-cp314-cp314d-macosx_26_0_arm64.whl",
             "correctionlib-2.8.0-cp314-cp314td-macosx_26_0_arm64.whl",
         }) {
        auto w = std::get<WheelFilename>(WheelFilename::parse(fname));
        assert(w.to_string() == fname);
    }

    // abi3t и сжатый abi3.abi3t
    {
        auto w = std::get<WheelFilename>(
            WheelFilename::parse("foo-1.2.3-cp315-abi3t-manylinux_2_17_x86_64.whl"));
        assert(w.abi_tags.size() == 1 && w.abi_tags[0] == yv::tags::AbiTag::abi3t());
    }
    {
        auto w = std::get<WheelFilename>(
            WheelFilename::parse("foo-1.2.3-cp315-abi3.abi3t-manylinux_2_17_x86_64.whl"));
        assert(w.abi_tags.size() == 2);
        assert(w.abi_tags[0] == yv::tags::AbiTag::abi3());
        assert(w.abi_tags[1] == yv::tags::AbiTag::abi3t());
    }

    std::cout << "  PASS: WheelFilename PEP 825 variants, freethreading, abi3t" << std::endl;
}

void test_wheel_filename_errors() {
    auto check_invalid = [](const char* fname, const std::string& expected_substr) {
        auto r = WheelFilename::parse(fname);
        assert(std::holds_alternative<WheelFilenameError>(r));
        std::string msg = std::get<WheelFilenameError>(r).what();
        assert(msg.find(expected_substr) != std::string::npos);
    };
    check_invalid("foo.rs", "Must end with .whl");
    check_invalid(".whl", "Must have a version");
    check_invalid("foo.whl", "Must have a version");
    check_invalid("foo-1.2.3.whl", "Must have a Python tag");
    check_invalid("foo-1.2.3-py3.whl", "Must have an ABI tag");
    check_invalid("foo-1.2.3-py3-none.whl", "Must have a platform tag");
    check_invalid("foo-1.2.3-202206090410-py3-none-any-whoopsie-whoops.whl",
                  "Must have 5 to 7 components, but has more");
    check_invalid("f!oo-1.2.3-py3-none-any.whl", "invalid package name");
    check_invalid("foo-x.y.z-py3-none-any.whl", "invalid version");
    check_invalid("foo-1.2.3-tag-py3-none-any-cpu.whl", "invalid build tag");
    check_invalid("foo-1.2.3-1/../../target-py3-none-any.whl", "invalid build tag");
    check_invalid("foo-1.2.3-py3-none-../target.whl", "Tag components must contain only ASCII");
    check_invalid("foo-1.2.3-py3-none-unknown..tag.whl", "Tag components must contain only ASCII");
    check_invalid("foo-1.2.3-py3-none-target:stream.whl", "Tag components must contain only ASCII");
    assert(std::holds_alternative<WheelFilenameError>(WheelFilename::parse_from_stem("foo-1.2.3-py3-none-any.whl")));

    std::cout << "  PASS: WheelFilename error diagnostics" << std::endl;
}

void test_wheel_filename_cache_key() {
    // Короткое имя -> version-tags
    {
        auto w = std::get<WheelFilename>(
            WheelFilename::parse("django_allauth-0.51.0-py3-none-any.whl"));
        assert(w.cache_key() == "0.51.0-py3-none-any");
    }
    // Длинное имя (musllinux_1_2) -> усечённая версия + digest-хеш (точное значение из upstream!)
    {
        auto w = std::get<WheelFilename>(WheelFilename::parse(
            "numpy-1.26.2-cp311-cp311-manylinux_2_17_x86_64.manylinux2014_x86_64.musllinux_1_2.whl"));
        assert(w.cache_key() == "1.26.2-5a2adc379b2dc214");
    }
    // Длинная версия -> усечение до 47 символов + дижест
    {
        auto w = std::get<WheelFilename>(WheelFilename::parse(
            "example-1.2.3.4.5.6.7.8.9.0.1.2.3.4.5.6.7.8.9.0.1.2.1.2.3.4.5.6.7.8.9.0.1.1.2-cp311-cp311-manylinux_2_17_x86_64.manylinux2014_x86_64.whl"));
        assert(w.cache_key() == "1.2.3.4.5.6.7.8.9.0.1.2.3.4.5.6.7.8.9.0.1.2.1.2-80bf8598e9647cf7");
    }
    // Variant label в cache key
    {
        auto w = std::get<WheelFilename>(
            WheelFilename::parse("dummy_project-0.0.1-py3-none-any-36266d4d.whl"));
        assert(w.cache_key() == "0.0.1-py3-none-any-36266d4d");
    }
    {
        std::string label(100, 'a');
        auto w1 = std::get<WheelFilename>(
            WheelFilename::parse("example-1-py3-none-any-" + label + ".whl"));
        auto w2 = std::get<WheelFilename>(
            WheelFilename::parse("example-1-py3-none-any-" + label + "b.whl"));
        assert(w1.cache_key() != w2.cache_key());
        assert(w1.cache_key().size() <= 64);
        assert(w2.cache_key().size() <= 64);
    }
    std::cout << "  PASS: WheelFilename cache_key (exact upstream digests)" << std::endl;
}

void test_wheel_compatibility() {
    using namespace yv::tags;
    // NetBSD регистронезависимая совместимость
    auto tags = std::get<Tags>(Tags::from_env(
        Platform(Os::net_bsd("11.0_STABLE"), Arch::X86_64),
        {3, 14}, "cpython", {3, 14}, TagsOptions{}));
    for (const auto& [suffix, expected] : std::vector<std::pair<const char*, bool>>{
             {"11_0_STABLE_amd64", true},
             {"11_0_stable_amd64", true},
             {"11_0_StAbLe_amd64", true},
             {"10_0_stable_amd64", false},
             {"11_0_stable_aarch64", false},
         }) {
        auto w = std::get<WheelFilename>(
            WheelFilename::parse(std::string("pyreqwest-0.13.0-cp314-cp314-netbsd_") + suffix + ".whl"));
        assert(w.is_compatible(tags) == expected);
        assert(w.compatibility(tags).is_compatible() == expected);
    }

    // Linux manylinux совместимость
    auto ml_tags = std::get<Tags>(Tags::from_env(
        Platform(Os::manylinux(2, 28), Arch::X86_64),
        {3, 12}, "cpython", {3, 12}, TagsOptions{true}));
    assert(std::get<WheelFilename>(
               WheelFilename::parse("numpy-2.0.0-cp312-cp312-manylinux_2_17_x86_64.manylinux2014_x86_64.whl"))
               .is_compatible(ml_tags));
    assert(std::get<WheelFilename>(
               WheelFilename::parse("numpy-2.0.0-py3-none-any.whl"))
               .is_compatible(ml_tags));
    assert(!std::get<WheelFilename>(
                WheelFilename::parse("numpy-2.0.0-cp312-cp312-win_amd64.whl"))
                .is_compatible(ml_tags));

    // PEP 825 variant несовместим
    {
        auto w = std::get<WheelFilename>(
            WheelFilename::parse("numpy-2.3.2-cp312-cp312-manylinux_2_17_x86_64-x86_64_v3_openblas.whl"));
        assert(!w.is_compatible(ml_tags));
        auto c = w.compatibility(ml_tags);
        assert(!c.is_compatible() && c.get_incompatible() == IncompatibleTag::Variant);
    }
    std::cout << "  PASS: WheelFilename compatibility with Tags" << std::endl;
}

// ============================================================================
// Тесты ExpandedTags
// ============================================================================

void test_expanded_tags() {
    using namespace yv::tags;
    auto env = std::get<Tags>(Tags::from_env(
        Platform(Os::manylinux(2, 28), Arch::X86_64),
        {3, 12}, "cpython", {3, 12}, TagsOptions{}));

    // Отдельные строки не комбинируются
    auto wheel_sep = std::get<ExpandedTags>(ExpandedTags::parse(
        std::vector<std::string_view>{"cp312-cp312-win_amd64", "cp311-cp311-linux_x86_64"}));
    assert(!wheel_sep.is_compatible(env));
    assert(wheel_sep.compatibility(env) ==
           TagCompatibility::make_incompatible(IncompatibleTag::Platform));

    // Единая сжатая строка комбинируется
    auto wheel_comb = std::get<ExpandedTags>(ExpandedTags::parse(
        std::vector<std::string_view>{"cp312.cp311-cp312.cp311-win_amd64.linux_x86_64"}));
    assert(wheel_comb.is_compatible(env));
    assert(wheel_comb.compatibility(env).is_compatible());

    // Простые и ошибочные формы
    auto simple = std::get<ExpandedTags>(ExpandedTags::parse(std::vector<std::string_view>{"py3-none-any"}));
    assert(simple.entries.size() == 1);
    assert(std::holds_alternative<ExpandedTagError>(ExpandedTags::parse_single("")));
    assert(std::holds_alternative<ExpandedTagError>(ExpandedTags::parse_single("python")));
    assert(std::holds_alternative<ExpandedTagError>(ExpandedTags::parse_single("py3-none")));
    assert(std::holds_alternative<ExpandedTagError>(ExpandedTags::parse_single("py3-none-any-extra")));

    std::cout << "  PASS: ExpandedTags" << std::endl;
}

// ============================================================================
// Тесты DistFilename
// ============================================================================

void test_dist_filename() {
    PackageName my_pkg("my-package");

    // Без расширения / пустое имя
    {
        auto err = DistFilename::try_from_filename_with_reason("0.1.0", my_pkg);
        assert(std::holds_alternative<DistFilenameError>(err));
        assert(std::get<DistFilenameError>(err).reason ==
               DistFilenameError::Kind::NoRecognizedExtension);
    }
    {
        auto err = DistFilename::try_from_filename_with_reason("", my_pkg);
        assert(std::holds_alternative<DistFilenameError>(err));
        assert(std::get<DistFilenameError>(err).reason ==
               DistFilenameError::Kind::NoRecognizedExtension);
    }
    // Невалидный wheel
    {
        auto err = DistFilename::try_from_filename_with_reason("not-a-wheel.whl", my_pkg);
        assert(std::holds_alternative<DistFilenameError>(err));
        assert(std::get<DistFilenameError>(err).reason == DistFilenameError::Kind::InvalidWheel);
    }
    // Валидный wheel
    {
        auto df = DistFilename::try_from_filename("my_package-0.1.0-py3-none-any.whl", my_pkg);
        assert(df.has_value() && df->is_wheel());
        assert(df->name().normalized() == "my-package");
        assert(df->version().to_string() == "0.1.0");
        assert(df->filetype() == "bdist_wheel");
        assert(df->to_string() == "my_package-0.1.0-py3-none-any.whl");
    }
    // Ненормализованные варианты имени wheel
    for (const char* fname : {
             "My_Package-0.1.0-py3-none-any.whl",
             "my.package-0.1.0-py3-none-any.whl",
             "my__package-0.1.0-py3-none-any.whl",
         }) {
        auto df = DistFilename::try_from_filename(fname, my_pkg);
        assert(df.has_value());
        assert(df->name().normalized() == "my-package");
    }
    // Несовпадение имени пакета
    {
        auto err = DistFilename::try_from_filename_with_reason(
            "other_package-0.1.0-py3-none-any.whl", my_pkg);
        assert(std::holds_alternative<DistFilenameError>(err));
        assert(std::get<DistFilenameError>(err).reason ==
               DistFilenameError::Kind::WheelNameMismatch);
        assert(std::string(std::get<DistFilenameError>(err).what()) ==
               "wheel name `other-package` does not match expected name `my-package`");
    }
    // Sdist
    {
        auto df = DistFilename::try_from_filename("my_package-0.1.0.tar.gz", my_pkg);
        assert(df.has_value() && df->is_source());
        assert(df->filetype() == "sdist");
        assert(df->to_string() == "my_package-0.1.0.tar.gz");
    }
    // Нормализованный разбор без подсказки (PEP 427: wheel использует `_`, sdist допускает `-`)
    {
        auto df = DistFilename::try_from_normalized_filename("my_package-1.2.3-py3-none-any.whl");
        assert(df.has_value() && df->is_wheel());
        auto sd = DistFilename::try_from_normalized_filename("my-package-1.2.3.tar.gz");
        assert(sd.has_value() && sd->is_source());
        assert(!DistFilename::try_from_normalized_filename("invalid.txt").has_value());
    }
    std::cout << "  PASS: DistFilename" << std::endl;
}

int main() {
    std::cout << "=== Distribution Filename Test Suite ===" << std::endl;
    test_build_tag();
    test_variant_label();
    test_extensions();
    test_source_dist_filename();
    test_egg_info_filename();
    test_wheel_filename_basic();
    test_wheel_filename_pep825_and_freethreading();
    test_wheel_filename_errors();
    test_wheel_filename_cache_key();
    test_wheel_compatibility();
    test_expanded_tags();
    test_dist_filename();
    std::cout << "=== ALL TESTS PASSED ===" << std::endl;
    return 0;
}
