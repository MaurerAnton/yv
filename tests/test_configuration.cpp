#include "yv/configuration.hpp"
#include "yv/torch.hpp"

#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

static int g_passed = 0;

#define TEST_ASSERT(cond)                                                                   \
    do {                                                                                    \
        if (!(cond)) {                                                                      \
            std::cerr << "FAIL: " << __FILE__ << ":" << __LINE__ << " (" << #cond << ")\n"; \
            std::exit(1);                                                                   \
        }                                                                                   \
    } while (0)

#define RUN_TEST(fn)                          \
    do {                                      \
        std::cout << "[RUN] " #fn "... ";     \
        std::cout.flush();                    \
        fn();                                 \
        std::cout << "OK\n";                  \
        ++g_passed;                           \
    } while (0)

using namespace yv::configuration;
using namespace yv::torch;

static void test_options_enums() {
    TEST_ASSERT(parse_index_strategy("first-index") == IndexStrategy::FirstIndex);
    TEST_ASSERT(parse_index_strategy("unsafe-first-match") == IndexStrategy::UnsafeFirstMatch);
    TEST_ASSERT(parse_index_strategy("unsafe-best-match") == IndexStrategy::UnsafeBestMatch);
    TEST_ASSERT(!parse_index_strategy("bad").has_value());

    TEST_ASSERT(parse_keyring_provider("auto") == KeyringProviderType::Auto);
    TEST_ASSERT(parse_keyring_provider("disabled") == KeyringProviderType::Disabled);
    TEST_ASSERT(parse_keyring_provider("subprocess") == KeyringProviderType::Subprocess);

    TEST_ASSERT(parse_resolution_mode("highest") == ResolutionMode::Highest);
    TEST_ASSERT(parse_resolution_mode("lowest") == ResolutionMode::Lowest);
    TEST_ASSERT(parse_resolution_mode("lowest-direct") == ResolutionMode::LowestDirect);

    TEST_ASSERT(parse_prerelease_mode("disallow") == PrereleaseMode::Disallow);
    TEST_ASSERT(parse_prerelease_mode("allow") == PrereleaseMode::Allow);
    TEST_ASSERT(parse_prerelease_mode("if-necessary") == PrereleaseMode::IfNecessary);
    TEST_ASSERT(parse_prerelease_mode("explicit") == PrereleaseMode::Explicit);
    TEST_ASSERT(parse_prerelease_mode("if-necessary-or-explicit") == PrereleaseMode::IfNecessaryOrExplicit);
    TEST_ASSERT(!prerelease_mode_allows_prereleases(PrereleaseMode::Disallow));
    TEST_ASSERT(prerelease_mode_allows_prereleases(PrereleaseMode::IfNecessary));
    TEST_ASSERT(prerelease_mode_requires_prereleases(PrereleaseMode::Allow));

    TEST_ASSERT(parse_fork_strategy("fewest") == ForkStrategy::Fewest);
    TEST_ASSERT(parse_fork_strategy("requires-python") == ForkStrategy::RequiresPython);

    TEST_ASSERT(parse_export_format("requirements.txt") == ExportFormat::RequirementsTxt);
    TEST_ASSERT(parse_export_format("pylock.toml") == ExportFormat::Pylock);
    TEST_ASSERT(parse_export_format("cyclonedx1.5") == ExportFormat::CycloneDx15);

    TEST_ASSERT(parse_project_build_backend("uv") == ProjectBuildBackend::Uv);
    TEST_ASSERT(parse_project_build_backend("yv") == ProjectBuildBackend::Uv);
    TEST_ASSERT(parse_project_build_backend("hatch") == ProjectBuildBackend::Hatch);
    TEST_ASSERT(parse_project_build_backend("maturin") == ProjectBuildBackend::Maturin);
    TEST_ASSERT(parse_project_build_backend("scikit") == ProjectBuildBackend::Scikit);

    TEST_ASSERT(parse_trusted_publishing("automatic") == TrustedPublishing::Automatic);
    TEST_ASSERT(parse_trusted_publishing("always") == TrustedPublishing::Always);
    TEST_ASSERT(parse_trusted_publishing("never") == TrustedPublishing::Never);

    TEST_ASSERT(dev_mode_from_args(true, false, false) == DevMode::Include);
    TEST_ASSERT(dev_mode_from_args(false, true, false) == DevMode::Exclude);
    TEST_ASSERT(dev_mode_from_args(true, false, true) == DevMode::Only);

    TEST_ASSERT(hash_checking_mode_from_args(true, std::nullopt) == HashCheckingMode::Require);
    TEST_ASSERT(hash_checking_mode_from_args(std::nullopt, true) == HashCheckingMode::Verify);
    TEST_ASSERT(hash_checking_is_require(HashCheckingMode::Require));
}

static void test_lower_bound() {
    const auto v = yv::Version::parse("1.2.3");
    TEST_ASSERT(lower_bound_specifiers(LowerBound::Lower, v).to_string() == ">=1.2.3");
    TEST_ASSERT(lower_bound_specifiers(LowerBound::Major, v).to_string() == ">=1.2.3, <2.0.0");
    TEST_ASSERT(lower_bound_specifiers(LowerBound::Minor, v).to_string() == ">=1.2.3, <1.3.0");
    TEST_ASSERT(lower_bound_specifiers(LowerBound::Exact, v).to_string() == "==1.2.3");

    const auto v0 = yv::Version::parse("0.1.2");
    TEST_ASSERT(lower_bound_specifiers(LowerBound::Major, v0).to_string() == ">=0.1.2, <0.2.0");

    auto rv = parse_required_version("0.5.0");
    TEST_ASSERT(rv.specifiers.to_string() == "==0.5.0");
    TEST_ASSERT(rv.contains(yv::Version::parse("0.5.0")));
    TEST_ASSERT(!rv.contains(yv::Version::parse("0.6.0")));
}

static void test_build_and_install_policies() {
    auto nb = NoBinary::from_args(std::nullopt, {yv::PackageName::parse("foo")});
    auto bld = NoBuild::from_args(std::nullopt, {yv::PackageName::parse("bar")});
    BuildOptions opts(nb, bld);
    TEST_ASSERT(opts.no_binary_package(yv::PackageName::parse("foo")));
    TEST_ASSERT(!opts.no_binary_package(yv::PackageName::parse("bar")));
    TEST_ASSERT(opts.no_build_package(yv::PackageName::parse("bar")));
    TEST_ASSERT(!opts.no_build_package(yv::PackageName::parse("foo")));

    auto all_nb = NoBinary::all().combine(nb);
    TEST_ASSERT(all_nb.is_all());
    auto reinstall = Reinstall::from_args(false, {yv::PackageName::parse("torch")});
    TEST_ASSERT(reinstall.contains(yv::PackageName::parse("torch")));
    TEST_ASSERT(!reinstall.contains(yv::PackageName::parse("numpy")));
}

static void test_trusted_host() {
    auto wildcard = TrustedHost::parse("*");
    TEST_ASSERT(wildcard.kind == TrustedHost::Kind::Wildcard);
    TEST_ASSERT(wildcard.matches_parts("https", "any.example.com", 443));

    auto host = TrustedHost::parse("example.com");
    TEST_ASSERT(host.to_string() == "example.com");
    TEST_ASSERT(host.matches_parts("https", "example.com", std::nullopt));
    TEST_ASSERT(!host.matches_parts("https", "other.com", std::nullopt));

    auto full = TrustedHost::parse("https://example.com:8443/path");
    TEST_ASSERT(full.scheme == "https");
    TEST_ASSERT(full.host == "example.com");
    TEST_ASSERT(full.port == 8443);
    TEST_ASSERT(full.to_string() == "https://example.com:8443");
    TEST_ASSERT(full.matches(yv::DisplaySafeUrl::parse("https://example.com:8443/simple/")));
    TEST_ASSERT(!full.matches(yv::DisplaySafeUrl::parse("http://example.com:8443/simple/")));
    TEST_ASSERT(!full.matches(yv::DisplaySafeUrl::parse("https://example.com:443/simple/")));

    bool threw_missing = false;
    try {
        (void)TrustedHost::parse("https://:80");
    } catch (const TrustedHostError& e) {
        threw_missing = e.kind == TrustedHostError::Kind::MissingHost;
    }
    TEST_ASSERT(threw_missing);

    bool threw_port = false;
    try {
        (void)TrustedHost::parse("example.com:99999");
    } catch (const TrustedHostError& e) {
        threw_port = e.kind == TrustedHostError::Kind::InvalidPort;
    }
    TEST_ASSERT(threw_port);
}

static void test_env_file() {
    auto ef = EnvFile::from_args({"a.env b\\ c.env", "d.env"}, false);
    TEST_ASSERT(ef.as_slice().size() == 3);
    TEST_ASSERT(ef.as_slice()[0] == "a.env");
    TEST_ASSERT(ef.as_slice()[1] == "b c.env");
    TEST_ASSERT(ef.as_slice()[2] == "d.env");
    TEST_ASSERT(EnvFile::from_args({"a.env"}, true).is_empty());

    const std::map<std::string, std::string> base = {{"BASE", "hello"}};
    const std::string content =
        "# comment\n"
        "export FOO=bar\n"
        "QUOTED=\"val $BASE ${MISSING:-fallback}\"\n"
        "SINGLE='$BASE'\n"
        "INLINE=abc # trailing comment\n";
    const auto parsed = EnvFile::parse_dotenv(content, base);
    TEST_ASSERT(parsed.at("FOO") == "bar");
    TEST_ASSERT(parsed.at("QUOTED") == "val hello fallback");
    TEST_ASSERT(parsed.at("SINGLE") == "$BASE");
    TEST_ASSERT(parsed.at("INLINE") == "abc");
}

static void test_target_triple() {
    auto linux_triple = TargetTriple::parse("x86_64-unknown-linux-gnu");
    TEST_ASSERT(linux_triple.manylinux_compatible());
    auto plat = linux_triple.platform();
    TEST_ASSERT(plat.os().kind == yv::tags::Os::Kind::Manylinux);
    TEST_ASSERT(plat.os().major == 2 && plat.os().minor == 28);
    TEST_ASSERT(plat.arch() == yv::tags::Arch::X86_64);

    auto ml = TargetTriple::parse("manylinux_2_31_x86_64");
    TEST_ASSERT(ml.platform().os().minor == 31);
    TEST_ASSERT(ml.platform().arch() == yv::tags::Arch::X86_64);

    auto win = TargetTriple::parse("windows");
    TEST_ASSERT(!win.manylinux_compatible());
    TEST_ASSERT(win.platform().os().kind == yv::tags::Os::Kind::Windows);

    auto musl = TargetTriple::parse("aarch64-unknown-linux-musl");
    TEST_ASSERT(musl.manylinux_compatible());
    TEST_ASSERT(musl.platform().os().kind == yv::tags::Os::Kind::Musllinux);

    auto arm_mac = TargetTriple::parse("aarch64-apple-darwin");
    TEST_ASSERT(!arm_mac.manylinux_compatible());
    TEST_ASSERT(arm_mac.platform().os().kind == yv::tags::Os::Kind::Macos);

    auto pyodide = TargetTriple::parse("wasm32-pyodide_2024_0");
    TEST_ASSERT(pyodide.platform().os().kind == yv::tags::Os::Kind::Pyodide);
    TEST_ASSERT(pyodide.platform().arch() == yv::tags::Arch::Wasm32);

    yv::MarkerEnvironment base;
    base.python_version = yv::Version::parse("3.12");
    base.sys_platform = "linux";
    auto env = TargetTriple::parse("x86_64-pc-windows-msvc").markers(base);
    TEST_ASSERT(env.os_name == "nt");
    TEST_ASSERT(env.sys_platform == "win32");
    TEST_ASSERT(env.platform_system == "Windows");
    TEST_ASSERT(env.platform_machine == "AMD64");
    TEST_ASSERT(env.python_version == yv::Version::parse("3.12"));
}

static void test_constraints_overrides_excludes() {
    auto req_foo = yv::Requirement::parse("foo>=1.0");
    auto req_bar = yv::Requirement::parse("bar>=2.0");
    auto constraint = yv::Requirement::parse("foo<2.0");

    auto cs = Constraints::from_requirements({constraint});
    auto applied = cs.apply({req_foo, req_bar});
    TEST_ASSERT(applied.size() == 3);

    auto ov = Overrides::from_requirements({yv::Requirement::parse("foo==1.5")});
    auto overridden = ov.apply_for_package(std::nullopt, {req_foo, req_bar});
    TEST_ASSERT(overridden.size() == 2);
    TEST_ASSERT(overridden[0].to_string().find("==1.5") != std::string::npos);

    PackageExclusion ex;
    ex.package = PackageExclusionTarget{yv::PackageName::parse("bar"), std::nullopt};
    ex.dependencies = {yv::PackageName::parse("foo")};
    auto exs = Excludes::from_entries({ex});
    TEST_ASSERT(exs.contains(yv::PackageName::parse("foo")));
    TEST_ASSERT(!exs.contains(yv::PackageName::parse("bar")));
}

static void test_groups_and_extras() {
    using namespace yv;
    auto extras = ExtrasSpecification::from_args(
        {ExtraName::parse("dev")}, {ExtraName::parse("docs")}, false, {}, false);
    auto with_def = extras.with_defaults(DefaultExtras::list({ExtraName::parse("test")}));
    TEST_ASSERT(with_def.contains(ExtraName::parse("dev")));
    TEST_ASSERT(with_def.contains(ExtraName::parse("test")));
    TEST_ASSERT(!with_def.contains(ExtraName::parse("docs")));
    TEST_ASSERT(with_def.prod());

    auto all = ExtrasSpecification::from_all_extras();
    auto all_no_docs = ExtrasSpecification::from_args(
        {}, {ExtraName::parse("docs")}, false, {}, true);
    TEST_ASSERT(all.contains(ExtraName::parse("docs")));
    TEST_ASSERT(!all_no_docs.contains(ExtraName::parse("docs")));

    auto dg = DependencyGroups::from_args(
        DevMode::Include, {}, {}, false, {}, false);
    TEST_ASSERT(dg.prod());
    TEST_ASSERT(dg.contains(yv::DEV_DEPENDENCIES));

    auto only_dg = DependencyGroups::from_args(
        std::nullopt, {}, {}, false, {GroupName::parse("lint")}, false);
    TEST_ASSERT(!only_dg.prod());
    TEST_ASSERT(only_dg.contains(GroupName::parse("lint")));
    TEST_ASSERT(!only_dg.contains(yv::DEV_DEPENDENCIES));
}

static void test_torch_backends_and_strategy() {
    // Разбор всех основных бэкендов и URL.
    TEST_ASSERT(parse_torch_backend("cpu") == yv::torch::TorchBackend::Cpu);
    TEST_ASSERT(parse_torch_backend("cu118") == yv::torch::TorchBackend::Cu118);
    TEST_ASSERT(parse_torch_backend("cu124") == yv::torch::TorchBackend::Cu124);
    TEST_ASSERT(parse_torch_backend("cu126") == yv::torch::TorchBackend::Cu126);
    TEST_ASSERT(parse_torch_backend("cu128") == yv::torch::TorchBackend::Cu128);
    TEST_ASSERT(parse_torch_backend("cu132") == yv::torch::TorchBackend::Cu132);
    TEST_ASSERT(parse_torch_backend("rocm6.3") == yv::torch::TorchBackend::Rocm63);
    TEST_ASSERT(parse_torch_backend("rocm6.2.4") == yv::torch::TorchBackend::Rocm624);
    TEST_ASSERT(parse_torch_backend("xpu") == yv::torch::TorchBackend::Xpu);
    TEST_ASSERT(!parse_torch_backend("unknown").has_value());

    TEST_ASSERT(torch_backend_index_url(yv::torch::TorchBackend::Cu128).to_string() ==
                "https://download.pytorch.org/whl/cu128");
    TEST_ASSERT(torch_backend_index_url(yv::torch::TorchBackend::Rocm63).to_string() ==
                "https://download.pytorch.org/whl/rocm6.3");
    TEST_ASSERT(torch_backend_index_url(yv::torch::TorchBackend::Cpu).to_string() ==
                "https://download.pytorch.org/whl/cpu");
    TEST_ASSERT(torch_backend_index_url(yv::torch::TorchBackend::Xpu).to_string() ==
                "https://download.pytorch.org/whl/xpu");

    auto parsed_backend = torch_backend_from_index(
        yv::dist::IndexUrl::parse("https://download.pytorch.org/whl/cu124"));
    TEST_ASSERT(parsed_backend == yv::torch::TorchBackend::Cu124);
    TEST_ASSERT(torch_backend_cuda_version(yv::torch::TorchBackend::Cu124) == yv::Version::parse("12.4"));
    TEST_ASSERT(torch_backend_rocm_version(yv::torch::TorchBackend::Rocm63) == yv::Version::parse("6.3"));

    auto cuda_url = TorchSource::cuda_index_url(12, 4);
    TEST_ASSERT(cuda_url.has_value() && cuda_url->to_string() == "https://download.pytorch.org/whl/cu124");
    auto rocm_url = TorchSource::rocm_index_url(6, 3);
    TEST_ASSERT(rocm_url.has_value() && rocm_url->to_string() == "https://download.pytorch.org/whl/rocm6.3");

    // Разбор версий NVIDIA драйвера.
    const std::string proc_content =
        "NVRM version: NVIDIA UNIX Open Kernel Module for x86_64  550.144.03  Release Build\n"
        "GCC version:  gcc version 12.3.0\n";
    auto proc_ver = NvidiaGpu::parse_proc_driver_nvidia_version(proc_content);
    TEST_ASSERT(proc_ver == yv::Version::parse("550.144.03"));
    TEST_ASSERT(NvidiaGpu::parse_nvidia_smi_driver_version("572.60\n572.60\n") ==
                yv::Version::parse("572.60"));
    TEST_ASSERT(NvidiaGpu::parse_nvidia_smi_driver_version("572.60\n") ==
                yv::Version::parse("572.60"));

    // Стратегия CUDA на Linux: драйвер 550.144.03 >= 525.60.13, < 580.
    auto linux_cuda = TorchStrategy::from_mode(
        TorchMode::Auto, yv::tags::Os::manylinux(2, 28),
        yv::Version::parse("550.144.03"), std::nullopt);
    TEST_ASSERT(linux_cuda.kind == TorchStrategy::Kind::Cuda);
    auto urls = linux_cuda.index_urls();
    TEST_ASSERT(!urls.empty());
    TEST_ASSERT(urls.back().to_string() == "https://download.pytorch.org/whl/cpu");
    TEST_ASSERT(urls[0].to_string() == "https://download.pytorch.org/whl/cu129");

    // Стратегия CUDA на Windows: драйвер 528.33 >= 528.33 (25 бэкендов CUDA <= 528.33 + CPU = 26).
    auto win_cuda = TorchStrategy::from_mode(
        TorchMode::Auto, yv::tags::Os::windows(),
        yv::Version::parse("528.33"), std::nullopt);
    auto win_urls = win_cuda.index_urls();
    TEST_ASSERT(win_urls.size() == 26);
    TEST_ASSERT(win_urls[0].to_string() == "https://download.pytorch.org/whl/cu129");

    // Стратегия AMD на Linux с gfx1100.
    auto amd = TorchStrategy::from_mode(
        TorchMode::Auto, yv::tags::Os::manylinux(2, 35),
        std::nullopt, AmdGpuArchitecture::Gfx1100);
    TEST_ASSERT(amd.kind == TorchStrategy::Kind::Amd);
    auto amd_urls = amd.index_urls();
    TEST_ASSERT(!amd_urls.empty());
    TEST_ASSERT(amd_urls.back().to_string() == "https://download.pytorch.org/whl/cpu");
    TEST_ASSERT(amd_urls[0].to_string() == "https://download.pytorch.org/whl/rocm7.2");

    // Стратегия XPU.
    auto xpu = TorchStrategy::from_mode(
        TorchMode::Xpu, yv::tags::Os::manylinux(2, 28));
    auto xpu_urls = xpu.index_urls();
    TEST_ASSERT(xpu_urls.size() == 1);
    TEST_ASSERT(xpu_urls[0].to_string() == "https://download.pytorch.org/whl/xpu");

    // Проверка применимости к пакетам.
    TEST_ASSERT(linux_cuda.applies_to(yv::PackageName::parse("torch")));
    TEST_ASSERT(linux_cuda.applies_to(yv::PackageName::parse("xformers")));
    TEST_ASSERT(!linux_cuda.applies_to(yv::PackageName::parse("numpy")));
    TEST_ASSERT(linux_cuda.has_system_dependency(yv::PackageName::parse("torch")));
    TEST_ASSERT(linux_cuda.has_system_dependency(yv::PackageName::parse("vllm")));
    TEST_ASSERT(!linux_cuda.has_system_dependency(yv::PackageName::parse("triton")));
}

int main() {
    RUN_TEST(test_options_enums);
    RUN_TEST(test_lower_bound);
    RUN_TEST(test_build_and_install_policies);
    RUN_TEST(test_trusted_host);
    RUN_TEST(test_env_file);
    RUN_TEST(test_target_triple);
    RUN_TEST(test_constraints_overrides_excludes);
    RUN_TEST(test_groups_and_extras);
    RUN_TEST(test_torch_backends_and_strategy);
    std::cout << "All " << g_passed << " configuration & torch tests passed.\n";
    return 0;
}
