#include "yv/python_types.hpp"

#include <cassert>
#include <filesystem>
#include <iostream>

using namespace yv::python;

namespace {

void test_implementation_names() {
    auto cp = parse_implementation_name("CPython");
    assert(std::holds_alternative<ImplementationName>(cp));
    assert(std::get<ImplementationName>(cp) == ImplementationName::CPython);
    assert(implementation_pretty(ImplementationName::PyPy) == "PyPy");
    assert(implementation_short_name(ImplementationName::CPython) == "cp");

    auto unknown = parse_implementation_name("rustpython");
    assert(std::holds_alternative<ImplementationError>(unknown));

    auto lenient = LenientImplementationName::parse("mypython");
    assert(lenient.is_unknown());
    assert(lenient.to_string() == "mypython");
    std::cout << "  PASS: implementation_names\n";
}

void test_version_and_requests() {
    auto v = PythonVersion::parse("3.12.8");
    assert(std::holds_alternative<PythonVersion>(v));
    const auto& pv = std::get<PythonVersion>(v);
    assert(pv.major() == 3 && pv.minor() == 12 && pv.patch() == 8);
    assert(!pv.is_free_threaded_default());
    assert(PythonVersion::from_components(3, 15, 0).is_free_threaded_default());

    auto vr1 = VersionRequest::parse("3.12");
    assert(std::holds_alternative<VersionRequest>(vr1));
    assert(std::get<VersionRequest>(vr1).matches_version(pv));
    assert(!std::get<VersionRequest>(vr1).matches_version(PythonVersion::from_components(3, 11, 9)));

    auto vr_ft = VersionRequest::parse("3.13t");
    assert(std::holds_alternative<VersionRequest>(vr_ft));
    assert(std::get<VersionRequest>(vr_ft).is_freethreaded());

    auto vr_range = VersionRequest::parse(">=3.10,<3.13");
    assert(std::holds_alternative<VersionRequest>(vr_range));
    assert(std::get<VersionRequest>(vr_range).matches_version(pv));

    auto pr1 = PythonRequest::parse("cpython@3.12.8");
    assert(pr1.kind() == PythonRequest::Kind::ImplementationVersion);
    assert(pr1.to_canonical_string() == "cpython@3.12.8");

    auto pr2 = PythonRequest::parse("pypy3.10");
    assert(pr2.kind() == PythonRequest::Kind::ImplementationVersion);
    assert(pr2.implementation_version().first == ImplementationName::PyPy);

    auto pr3 = PythonRequest::parse("/usr/bin/python3");
    assert(pr3.kind() == PythonRequest::Kind::File);
    std::cout << "  PASS: version_and_requests\n";
}

void test_installation_key() {
    auto parsed = PythonInstallationKey::parse("cpython-3.12.8-linux-x86_64-gnu");
    assert(std::holds_alternative<PythonInstallationKey>(parsed));
    const auto& k = std::get<PythonInstallationKey>(parsed);
    assert(k.major == 3 && k.minor == 12 && k.patch == 8);
    assert(k.to_string() == "cpython-3.12.8-linux-x86_64-gnu");
    assert(k.executable_name_minor() == "python3.12");

    auto ft = PythonInstallationKey::parse("cpython-3.13.1+freethreaded-macos-aarch64-none");
    assert(std::holds_alternative<PythonInstallationKey>(ft));
    assert(std::get<PythonInstallationKey>(ft).executable_name_minor() == "python3.13t");
    assert(std::get<PythonInstallationKey>(ft).to_string() ==
           "cpython-3.13.1+freethreaded-macos-aarch64-none");

    auto dl = PythonDownloadRequest::parse("cpython-3.12-linux-x86_64-gnu");
    assert(std::holds_alternative<PythonDownloadRequest>(dl));
    assert(std::get<PythonDownloadRequest>(dl).satisfied_by_key(k));
    std::cout << "  PASS: installation_key\n";
}

void test_version_file() {
    auto tmp = std::filesystem::temp_directory_path() / "yv_test_python_version_file";
    std::filesystem::remove_all(tmp);
    std::filesystem::create_directories(tmp / "sub" / "nested");

    auto pinned = PythonVersionFile::pin(tmp, PythonRequest::parse("3.12.8"));
    assert(std::filesystem::exists(pinned.path()));

    auto found = PythonVersionFile::discover(tmp / "sub" / "nested",
                                             DiscoveryOptions{}.with_stop_discovery_at(tmp));
    assert(found.has_value());
    assert(found->version() != nullptr);
    assert(found->version()->to_canonical_string() == "3.12.8");

    std::filesystem::remove_all(tmp);
    std::cout << "  PASS: version_file\n";
}

} // namespace

int main() {
    std::cout << "=== yv-python-types Test Suite ===\n";
    test_implementation_names();
    test_version_and_requests();
    test_installation_key();
    test_version_file();
    std::cout << "=== ALL PYTHON TYPES TESTS PASSED ===\n";
    return 0;
}
