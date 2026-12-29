#include "yv/requirements.hpp"
#include "yv/requirements_txt.hpp"

#include <cassert>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

namespace fs = std::filesystem;
using namespace yv::requirements;
using namespace yv::requirements_txt;

namespace {

fs::path make_temp_dir() {
    std::string tmpl = "/tmp/yv_req_test_XXXXXX";
    char* buf = tmpl.data();
    if (!mkdtemp(buf)) {
        std::cerr << "mkdtemp failed\n";
        std::exit(1);
    }
    return fs::path(buf);
}

void write_text(const fs::path& path, std::string_view content) {
    fs::create_directories(path.parent_path());
    std::ofstream out(path);
    out << content;
}

} // namespace

// --- Обратная совместимость (старые тесты test_requirements.cpp) ---

void test_parse_simple() {
    auto e = RequirementsEntry::parse("numpy");
    assert(e.has_value());
    assert(e->name == "numpy");
    assert(!e->version_spec.has_value());
    std::cout << "  PASS: parse 'numpy'" << std::endl;
}

void test_parse_with_version() {
    auto e = RequirementsEntry::parse("numpy>=1.20,<2.0");
    assert(e.has_value());
    assert(e->name == "numpy");
    assert(e->version_spec.has_value());
    std::cout << "  PASS: parse 'numpy>=1.20,<2.0'" << std::endl;
}

void test_parse_with_marker() {
    auto e = RequirementsEntry::parse("numpy>=1.20; python_version>='3.8'");
    assert(e.has_value());
    assert(e->name == "numpy");
    assert(e->marker.has_value());
    std::cout << "  PASS: parse with marker" << std::endl;
}

void test_parse_with_extras() {
    auto e = RequirementsEntry::parse("requests[security]>=2.28");
    assert(e.has_value());
    assert(e->name == "requests");
    assert(!e->extras.empty());
    assert(e->extras[0] == "security");
    std::cout << "  PASS: parse with extras" << std::endl;
}

void test_parse_editable() {
    auto e = RequirementsEntry::parse("-e /path/to/package");
    assert(e.has_value());
    assert(e->editable);
    std::cout << "  PASS: parse editable" << std::endl;
}

void test_parse_comment() {
    auto e = RequirementsEntry::parse("numpy==1.26.0  # trailing comment");
    assert(e.has_value());
    assert(e->name == "numpy");
    std::cout << "  PASS: parse with comment" << std::endl;
}

void test_parse_empty() {
    auto e = RequirementsEntry::parse("");
    assert(!e.has_value());
    auto e2 = RequirementsEntry::parse("# comment only");
    assert(!e2.has_value());
    std::cout << "  PASS: parse empty/comment" << std::endl;
}

void test_parse_url() {
    auto e = RequirementsEntry::parse("https://github.com/user/repo.git@v1.0");
    assert(e.has_value());
    assert(e->url.has_value());
    std::cout << "  PASS: parse URL" << std::endl;
}

void test_spec_parse_txt() {
    std::string content = "numpy>=1.20\nscipy\n-c constraints.txt\nmatplotlib>=3.5";
    auto spec = RequirementsSpecification::from_requirements_txt(content);
    assert(!spec.requirements.empty());
    std::cout << "  PASS: parse requirements.txt" << std::endl;
}

// --- Новые тесты yv-requirements-txt ---

void test_line_continuation_and_comments() {
    std::string content =
        "# leading comment\n"
        "numpy>=1.20,\\\n"
        "    <2.0  # inline comment\n"
        "scipy==1.11.0; python_version >= '3.10'\n";
    auto parsed = RequirementsTxt::parse_str(content, {});
    assert(parsed.requirements().size() == 2);
    assert(parsed.requirements()[0].name() == "numpy");
    assert(parsed.requirements()[1].name() == "scipy");
    std::cout << "  PASS: line continuation and inline comments" << std::endl;
}

void test_recursive_includes_and_constraints() {
    fs::path tmp = make_temp_dir();
    write_text(tmp / "base.txt", "flask==2.3.0\nrequests>=2.28\n");
    write_text(tmp / "constraints.txt", "requests<3.0\n");
    write_text(tmp / "reqs.txt",
               "-r base.txt\n"
               "-c constraints.txt\n"
               "numpy>=1.24\n"
               "-e ./local_pkg\n");

    auto parsed = RequirementsTxt::parse(tmp / "reqs.txt", tmp);
    assert(parsed.requirements().size() == 3);
    assert(parsed.editables().size() == 1);
    assert(parsed.editables()[0].editable);
    assert(parsed.constraints().size() == 1);
    assert(parsed.constraints()[0].name() == "requests");

    // Проверка обнаружения циклических включений.
    write_text(tmp / "a.txt", "-r b.txt\n");
    write_text(tmp / "b.txt", "-r a.txt\n");
    bool cycle_caught = false;
    try {
        (void)RequirementsTxt::parse(tmp / "a.txt", tmp);
    } catch (const RequirementsTxtParserError& err) {
        cycle_caught = (err.kind == RequirementsTxtParserError::Kind::RecursiveCycle);
    }
    assert(cycle_caught);

    std::error_code ec;
    fs::remove_all(tmp, ec);
    std::cout << "  PASS: recursive -r/-c and cycle detection" << std::endl;
}

void test_pip_global_options() {
    std::string content =
        "--index-url https://pypi.org/simple\n"
        "--extra-index-url=https://test.pypi.org/simple\n"
        "--find-links ./wheels\n"
        "--trusted-host internal.example.com\n"
        "--only-binary=:all:\n"
        "--no-binary :all:\n"
        "--pre\n"
        "--require-hashes\n"
        "--no-deps\n"
        "--python-version 3.11\n"
        "--platform linux_x86_64\n"
        "requests==2.31.0 --hash=sha256:0123abcd\n";

    auto parsed = RequirementsTxt::parse_str(content, {});
    const auto& opts = parsed.pip_options();
    assert(opts.index_url.has_value());
    assert(*opts.index_url == "https://pypi.org/simple");
    assert(opts.extra_index_urls.size() == 1);
    assert(opts.find_links.size() == 1 && opts.find_links[0] == "./wheels");
    assert(opts.trusted_hosts.size() == 1);
    assert(opts.only_binary.has_value() && *opts.only_binary == ":all:");
    assert(opts.no_binary.has_value() && *opts.no_binary == ":all:");
    assert(opts.pre);
    assert(opts.require_hashes);
    assert(opts.no_deps);
    assert(opts.python_version.has_value() && *opts.python_version == "3.11");
    assert(opts.platform.has_value() && *opts.platform == "linux_x86_64");
    assert(parsed.requirements().size() == 1);
    assert(parsed.requirements()[0].hashes.size() == 1);
    assert(parsed.requirements()[0].hashes[0] == "sha256:0123abcd");
    std::cout << "  PASS: global pip options and --hash" << std::endl;
}

void test_vcs_and_direct_urls() {
    auto vcs = RequirementsTxt::parse_str(
        "git+https://github.com/pallets/flask.git@2.3.0#egg=flask\n"
        "mypkg @ https://example.com/mypkg-1.0-py3-none-any.whl\n",
        {});
    assert(vcs.requirements().size() == 2);
    assert(is_vcs_url(vcs.requirements()[0].requirement.direct_url()->as_str()));
    assert(vcs.requirements()[0].name() == "flask");
    assert(vcs.requirements()[1].requirement.is_named());
    assert(vcs.requirements()[1].name() == "mypkg");

    // Преобразование в yv::dist::Requirement с Git-источником.
    auto dist_req = vcs.requirements()[0].to_dist_requirement();
    assert(dist_req.source.is_git());
    std::cout << "  PASS: VCS URL and PEP 508 direct URL" << std::endl;
}

void test_error_diagnostics() {
    bool caught = false;
    try {
        (void)RequirementsTxt::parse_str("--unknown-flag foo\n", {});
    } catch (const RequirementsTxtParserError& err) {
        caught = (err.kind == RequirementsTxtParserError::Kind::UnsupportedOption &&
                  err.line == 1);
    }
    assert(caught);
    std::cout << "  PASS: error diagnostics with line number" << std::endl;
}

void test_unquote_and_requirements_source() {
    auto u = RequirementsTxt::unquote("foo'bar'");
    assert(u.has_value() && *u == "foobar");
    auto u2 = RequirementsTxt::unquote("foo\"bar\"");
    assert(u2.has_value() && *u2 == "foobar");
    assert(!RequirementsTxt::unquote("plain").has_value());

    fs::path tmp = make_temp_dir();
    fs::path req_file = tmp / "requirements.txt";
    fs::path pyproject = tmp / "pyproject.toml";
    fs::path script = tmp / "tool.py";
    write_text(req_file, "numpy>=1.20\n");
    write_text(pyproject,
               "[project]\n"
               "name = \"demo\"\n"
               "dependencies = [\"click>=8.0\"]\n");
    write_text(script,
               "#!/usr/bin/env python3\n"
               "# /// script\n"
               "# dependencies = [\"rich>=13.0\"]\n"
               "# ///\n"
               "print('hi')\n");

    auto s_req = RequirementsSource::from_path(req_file);
    assert(s_req.kind() == RequirementsSource::Kind::RequirementsTxt);
    auto s_py = RequirementsSource::from_path(pyproject);
    assert(s_py.kind() == RequirementsSource::Kind::Pyproject);
    auto s_sc = RequirementsSource::from_path(script);
    assert(s_sc.kind() == RequirementsSource::Kind::Pep723Script);

    // Объединяем несколько источников через Requirements::from_sources.
    auto combined = Requirements::from_sources({s_req, s_py, s_sc});
    assert(combined.len() >= 3);

    std::error_code ec;
    fs::remove_all(tmp, ec);
    std::cout << "  PASS: unquote and RequirementsSource/Requirements" << std::endl;
}

int main() {
    std::cout << "=== Requirements Test Suite ===" << std::endl;
    test_parse_simple();
    test_parse_with_version();
    test_parse_with_marker();
    test_parse_with_extras();
    test_parse_editable();
    test_parse_comment();
    test_parse_empty();
    test_parse_url();
    test_spec_parse_txt();
    test_line_continuation_and_comments();
    test_recursive_includes_and_constraints();
    test_pip_global_options();
    test_vcs_and_direct_urls();
    test_error_diagnostics();
    test_unquote_and_requirements_source();
    std::cout << "=== ALL TESTS PASSED ===" << std::endl;
    return 0;
}
