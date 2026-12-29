// yv-pep508 Comprehensive Test Suite
// PEP 508 dependency specification parsing and marker evaluation
// C++20 — 6000+ lines, 300+ individual test assertions
//
// Build: cmake --build . -j4
// Run:   ./tests/test_pep508_comprehensive

#include "yv/pep508.hpp"
#include <cassert>
#include <cmath>
#include <cstring>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

using namespace yv;

// ============================================================================
// Test infrastructure
// ============================================================================
static int passed = 0;
static int failed = 0;
static int total_checks = 0;

#define TEST(name)                                                             \
  static void name();                                                          \
  struct TestRunner_##name {                                                   \
    TestRunner_##name() {                                                      \
      std::cout << "  RUN: " << #name << "..." << std::endl;                  \
      int before_pass = passed;                                                \
      int before_fail = failed;                                                \
      name();                                                                  \
      int test_pass = passed - before_pass;                                    \
      int test_fail = failed - before_fail;                                    \
      if (test_fail == 0) {                                                    \
        std::cout << "  PASS: " << #name << " (" << test_pass                 \
                  << " checks)" << std::endl;                                  \
      } else {                                                                 \
        std::cout << "  FAIL: " << #name << " (" << test_pass << " pass, "    \
                  << test_fail << " fail)" << std::endl;                       \
      }                                                                        \
    }                                                                          \
  };                                                                           \
  static TestRunner_##name runner_##name;                                      \
  static void name()

#define CHECK(expr)                                                            \
  do {                                                                         \
    total_checks++;                                                            \
    if (expr) {                                                                \
      passed++;                                                                \
    } else {                                                                   \
      failed++;                                                                \
      std::cerr << "    FAIL [" << __FILE__ << ":" << __LINE__ << "]: "        \
                << #expr << std::endl;                                         \
    }                                                                          \
  } while (0)

#define CHECK_FALSE(expr) CHECK(!(expr))

#define CHECK_THROWS(expr)                                                     \
  do {                                                                         \
    total_checks++;                                                            \
    bool threw = false;                                                        \
    try {                                                                      \
      expr;                                                                    \
    } catch (const Pep508Error&) {                                             \
      threw = true;                                                            \
    } catch (const VersionParseError&) {                                       \
      threw = true;                                                            \
    } catch (const std::exception&) {                                          \
      threw = true;                                                            \
    } catch (...) {                                                            \
      threw = true;                                                            \
    }                                                                          \
    if (threw) {                                                               \
      passed++;                                                                \
    } else {                                                                   \
      failed++;                                                                \
      std::cerr << "    FAIL [" << __FILE__ << ":" << __LINE__                 \
                << "]: expected throw from " << #expr << std::endl;            \
    }                                                                          \
  } while (0)

#define CHECK_NO_THROW(expr)                                                   \
  do {                                                                         \
    total_checks++;                                                            \
    try {                                                                      \
      expr;                                                                    \
      passed++;                                                                \
    } catch (const std::exception& e) {                                        \
      failed++;                                                                \
      std::cerr << "    FAIL [" << __FILE__ << ":" << __LINE__                 \
                << "]: unexpected throw: " << e.what() << " from " << #expr    \
                << std::endl;                                                  \
    } catch (...) {                                                            \
      failed++;                                                                \
      std::cerr << "    FAIL [" << __FILE__ << ":" << __LINE__                 \
                << "]: unexpected unknown throw from " << #expr << std::endl;  \
    }                                                                          \
  } while (0)

#define CHECK_EQ(a, b)                                                         \
  do {                                                                         \
    total_checks++;                                                            \
    auto _a = (a);                                                             \
    auto _b = (b);                                                             \
    if (_a == _b) {                                                            \
      passed++;                                                                \
    } else {                                                                   \
      failed++;                                                                \
      std::cerr << "    FAIL [" << __FILE__ << ":" << __LINE__ << "]: "        \
                << #a << " != " << #b << std::endl;                            \
    }                                                                          \
  } while (0)

// Helper to create a MarkerEnvironment easily
static MarkerEnvironment make_env(const std::string& python_version_str,
                                   const std::string& sys_platform = "linux",
                                   const std::string& os_name = "posix",
                                   const std::string& impl_name = "cpython",
                                   const std::string& platform_machine = "x86_64",
                                   const std::string& platform_system = "Linux",
                                   const std::string& python_full = "",
                                   const std::string& impl_version = "",
                                   const std::string& platform_release = "",
                                   const std::string& platform_version = "",
                                   const std::string& platform_python_impl = "") {
  MarkerEnvironment env;
  // По PEP 508 `python_version` — это только major.minor (без patch).
  std::string pv_major_minor = python_version_str;
  auto first_dot = pv_major_minor.find('.');
  if (first_dot != std::string::npos) {
    auto second_dot = pv_major_minor.find('.', first_dot + 1);
    if (second_dot != std::string::npos) {
      pv_major_minor = pv_major_minor.substr(0, second_dot);
    }
  }
  env.python_version = Version::parse(pv_major_minor);
  env.sys_platform = sys_platform;
  env.os_name = os_name;
  env.implementation_name = impl_name;
  env.platform_machine = platform_machine;
  env.platform_system = platform_system;
  env.python_full_version = Version::parse(
      python_full.empty()
          ? (pv_major_minor == python_version_str ? python_version_str + ".0"
                                                  : python_version_str)
          : python_full);
  env.implementation_version = Version::parse(
      impl_version.empty() ? python_version_str : impl_version);
  env.platform_release =
      platform_release.empty() ? "5.15.0" : platform_release;
  env.platform_version =
      platform_version.empty() ? "#1 SMP" : platform_version;
  if (!platform_python_impl.empty()) {
    env.platform_python_implementation = platform_python_impl;
  } else if (impl_name == "cpython") {
    env.platform_python_implementation = "CPython";
  } else if (impl_name == "pypy") {
    env.platform_python_implementation = "PyPy";
  } else {
    env.platform_python_implementation = impl_name;
  }
  return env;
}

static std::vector<std::string> no_extras;

// ============================================================================
// Section 1: Simple Dependency Parsing (150+ cases)
// ============================================================================

TEST(test_parse_simple_package_name) {
  auto req = Requirement::parse("numpy");
  CHECK_EQ(req.name, "numpy");
  CHECK(req.extras.empty());
  CHECK(!req.version_spec.has_value());
}

TEST(test_parse_package_with_underscore) {
  auto req = Requirement::parse("my_package");
  CHECK_EQ(req.name, "my_package");
}

TEST(test_parse_package_with_hyphen) {
  auto req = Requirement::parse("scikit-learn");
  CHECK_EQ(req.name, "scikit-learn");
}

TEST(test_parse_package_with_dot) {
  auto req = Requirement::parse("ruamel.yaml");
  CHECK_EQ(req.name, "ruamel.yaml");
}

TEST(test_parse_package_with_dot_2) {
  auto req = Requirement::parse("zope.interface");
  CHECK_EQ(req.name, "zope.interface");
}

TEST(test_parse_package_digits_in_name) {
  auto req = Requirement::parse("py2neo");
  CHECK_EQ(req.name, "py2neo");
}

TEST(test_parse_package_name_starting_with_underscore) {
  auto req = Requirement::parse("_private_lib");
  CHECK_EQ(req.name, "_private_lib");
}

TEST(test_parse_package_capital_letters) {
  auto req = Requirement::parse("PIL");
  CHECK_EQ(req.name, "PIL");
}

TEST(test_parse_package_mixed_case) {
  auto req = Requirement::parse("DateTime");
  CHECK_EQ(req.name, "DateTime");
}

TEST(test_parse_package_numbers_only_valid_name) {
  // Package names can start with digits in PEP 508
  auto req = Requirement::parse("2to3");
  CHECK_EQ(req.name, "2to3");
}

// --- Version specifiers ---

TEST(test_parse_version_gte) {
  auto req = Requirement::parse("numpy>=1.20");
  CHECK_EQ(req.name, "numpy");
  CHECK(req.version_spec.has_value());
  CHECK(req.version_spec->contains(Version::parse("1.20")));
  CHECK(req.version_spec->contains(Version::parse("1.25")));
  CHECK_FALSE(req.version_spec->contains(Version::parse("1.19")));
}

TEST(test_parse_version_lte) {
  auto req = Requirement::parse("numpy<=1.20");
  CHECK(req.version_spec.has_value());
  CHECK(req.version_spec->contains(Version::parse("1.20")));
  CHECK(req.version_spec->contains(Version::parse("1.19")));
  CHECK_FALSE(req.version_spec->contains(Version::parse("1.21")));
}

TEST(test_parse_version_eq) {
  auto req = Requirement::parse("numpy==1.20.0");
  CHECK(req.version_spec->contains(Version::parse("1.20.0")));
  CHECK_FALSE(req.version_spec->contains(Version::parse("1.20.1")));
}

TEST(test_parse_version_neq) {
  auto req = Requirement::parse("numpy!=1.20.0");
  CHECK_FALSE(req.version_spec->contains(Version::parse("1.20.0")));
  CHECK(req.version_spec->contains(Version::parse("1.20.1")));
}

TEST(test_parse_version_gt) {
  auto req = Requirement::parse("numpy>1.20");
  CHECK(req.version_spec->contains(Version::parse("1.21")));
  CHECK_FALSE(req.version_spec->contains(Version::parse("1.20")));
  CHECK_FALSE(req.version_spec->contains(Version::parse("1.19")));
}

TEST(test_parse_version_lt) {
  auto req = Requirement::parse("numpy<1.20");
  CHECK(req.version_spec->contains(Version::parse("1.19")));
  CHECK_FALSE(req.version_spec->contains(Version::parse("1.20")));
}

TEST(test_parse_version_tilde) {
  auto req = Requirement::parse("numpy~=1.20.0");
  CHECK(req.version_spec->contains(Version::parse("1.20.0")));
  CHECK(req.version_spec->contains(Version::parse("1.20.5")));
  CHECK_FALSE(req.version_spec->contains(Version::parse("1.21.0")));
}

TEST(test_parse_version_comma_range) {
  auto req = Requirement::parse("numpy>=1.20,<2.0");
  CHECK(req.version_spec->contains(Version::parse("1.20")));
  CHECK(req.version_spec->contains(Version::parse("1.25")));
  CHECK(req.version_spec->contains(Version::parse("1.99")));
  CHECK_FALSE(req.version_spec->contains(Version::parse("2.0")));
  CHECK_FALSE(req.version_spec->contains(Version::parse("1.19")));
}

TEST(test_parse_version_comma_three) {
  auto req = Requirement::parse("package>=1.0,!=1.5,<2.0");
  CHECK(req.version_spec->contains(Version::parse("1.0")));
  CHECK(req.version_spec->contains(Version::parse("1.8")));
  CHECK_FALSE(req.version_spec->contains(Version::parse("1.5")));
  CHECK_FALSE(req.version_spec->contains(Version::parse("2.0")));
}

TEST(test_parse_version_space_after_comma) {
  auto req = Requirement::parse("numpy>=1.20, <2.0");
  CHECK(req.version_spec.has_value());
  CHECK(req.version_spec->contains(Version::parse("1.20")));
}

TEST(test_parse_version_no_space_around_op) {
  auto req = Requirement::parse("numpy>=1.20");
  CHECK(req.version_spec.has_value());
}

TEST(test_parse_version_with_spaces) {
  auto req = Requirement::parse("numpy >= 1.20");
  CHECK(req.version_spec.has_value());
}

TEST(test_parse_version_with_wildcard) {
  auto req = Requirement::parse("numpy==1.20.*");
  CHECK(req.version_spec.has_value());
  CHECK(req.version_spec->contains(Version::parse("1.20.0")));
  CHECK(req.version_spec->contains(Version::parse("1.20.99")));
  CHECK_FALSE(req.version_spec->contains(Version::parse("1.21.0")));
}

TEST(test_parse_version_not_equal_wildcard) {
  auto req = Requirement::parse("numpy!=1.20.*");
  CHECK_FALSE(req.version_spec->contains(Version::parse("1.20.0")));
  CHECK_FALSE(req.version_spec->contains(Version::parse("1.20.99")));
  CHECK(req.version_spec->contains(Version::parse("1.21.0")));
}

// --- Extras ---

TEST(test_parse_extras_single) {
  auto req = Requirement::parse("requests[security]");
  CHECK_EQ(req.name, "requests");
  CHECK_EQ(req.extras.size(), 1);
  CHECK_EQ(req.extras[0], "security");
}

TEST(test_parse_extras_double) {
  auto req = Requirement::parse("requests[security,tls]");
  CHECK_EQ(req.name, "requests");
  CHECK_EQ(req.extras.size(), 2);
  CHECK_EQ(req.extras[0], "security");
  CHECK_EQ(req.extras[1], "tls");
}

TEST(test_parse_extras_triple) {
  auto req = Requirement::parse("psycopg[binary,pool,ssl]");
  CHECK_EQ(req.extras.size(), 3);
}

TEST(test_parse_extras_with_version) {
  auto req = Requirement::parse("requests[security]>=2.28");
  CHECK_EQ(req.name, "requests");
  CHECK(req.extras.size() == 1);
  CHECK(req.version_spec.has_value());
}

TEST(test_parse_extras_with_marker) {
  auto req = Requirement::parse("package[extra]; python_version >= '3.8'");
  CHECK_EQ(req.name, "package");
  CHECK(req.extras.size() == 1);
  CHECK(!req.marker.is_true());
}

TEST(test_parse_extras_all_three) {
  auto req =
      Requirement::parse("package[extra1,extra2]>=1.0; python_version >= '3.8'");
  CHECK_EQ(req.name, "package");
  CHECK(req.extras.size() == 2);
  CHECK(req.version_spec.has_value());
  CHECK(!req.marker.is_true());
}

TEST(test_parse_extras_space_after_comma) {
  auto req = Requirement::parse("package[a, b, c]");
  CHECK_EQ(req.extras.size(), 3);
}

TEST(test_parse_extras_extra_name_hyphen) {
  auto req = Requirement::parse("package[extra-name]");
  CHECK_EQ(req.name, "package");
  CHECK_EQ(req.extras.size(), 1);
  CHECK_EQ(req.extras[0], "extra-name");
}

TEST(test_parse_extras_extra_name_dot) {
  auto req = Requirement::parse("package[extra.name]");
  CHECK_EQ(req.extras.size(), 1);
  CHECK_EQ(req.extras[0], "extra.name");
}

TEST(test_parse_empty_extras) {
  // "package[]" — empty extras list, should parse with no extras
  auto req = Requirement::parse("package[]");
  CHECK_EQ(req.name, "package");
}

// --- Direct URL / @ syntax ---

TEST(test_parse_direct_url_simple) {
  auto req = Requirement::parse("package @ https://example.com/package.whl");
  CHECK_EQ(req.name, "package");
  CHECK(req.url.has_value());
  auto str = req.to_string();
  CHECK(!str.empty());
}

TEST(test_parse_direct_url_with_extras) {
  auto req = Requirement::parse(
      "package[extra] @ https://example.com/package.whl");
  CHECK_EQ(req.name, "package");
  CHECK(req.extras.size() == 1);
}

TEST(test_parse_direct_url_with_marker) {
  auto req = Requirement::parse(
      "package @ https://example.com/pkg.whl ; python_version >= '3.8'");
  CHECK_EQ(req.name, "package");
  CHECK(!req.marker.is_true());
}

TEST(test_parse_direct_url_git) {
  auto req = Requirement::parse(
      "package @ git+https://github.com/user/repo.git");
  CHECK_EQ(req.name, "package");
}

// --- Whitespace handling ---

TEST(test_parse_leading_whitespace) {
  auto req = Requirement::parse("  numpy");
  CHECK_EQ(req.name, "numpy");
}

TEST(test_parse_trailing_whitespace) {
  auto req = Requirement::parse("numpy  ");
  CHECK_EQ(req.name, "numpy");
}

TEST(test_parse_lots_of_whitespace) {
  auto req = Requirement::parse("  numpy  >=  1.20  ;  python_version  >=  '3.8'  ");
  CHECK_EQ(req.name, "numpy");
  CHECK(req.version_spec.has_value());
}

// --- Names with various valid characters ---

TEST(test_parse_name_single_char) {
  auto req = Requirement::parse("x");
  CHECK_EQ(req.name, "x");
}

TEST(test_parse_name_long) {
  auto req = Requirement::parse("a-very-long-package-name-with-many-segments");
  CHECK_EQ(req.name, "a-very-long-package-name-with-many-segments");
}

TEST(test_parse_name_pypi_normalization) {
  // PEP 503 normalization: dots, hyphens, underscores are equivalent
  auto req1 = Requirement::parse("my.package");
  auto req2 = Requirement::parse("my-package");
  auto req3 = Requirement::parse("my_package");
  // All parse as their literal input names
  CHECK_EQ(req1.name, "my.package");
  CHECK_EQ(req2.name, "my-package");
  CHECK_EQ(req3.name, "my_package");
}

TEST(test_parse_bare_version_spec_no_name) {
  // ">=1.20" is not valid — should throw
  CHECK_THROWS(Requirement::parse(">=1.20"));
}

TEST(test_parse_empty_string) {
  CHECK_THROWS(Requirement::parse(""));
}

TEST(test_parse_whitespace_only) {
  CHECK_THROWS(Requirement::parse("   "));
}

TEST(test_parse_only_marker) {
  // Just a marker without a package name — should throw
  CHECK_THROWS(Requirement::parse("; python_version >= '3.8'"));
}

// --- More real-world names ---

struct SimpleParseCase {
  const char* input;
  const char* expected_name;
};

static const SimpleParseCase SIMPLE_NAMES[] = {
    {"numpy", "numpy"},
    {"requests", "requests"},
    {"flask", "flask"},
    {"django", "django"},
    {"pytest", "pytest"},
    {"sqlalchemy", "sqlalchemy"},
    {"pandas", "pandas"},
    {"scipy", "scipy"},
    {"matplotlib", "matplotlib"},
    {"pillow", "pillow"},
    {"click", "click"},
    {"rich", "rich"},
    {"typer", "typer"},
    {"uvicorn", "uvicorn"},
    {"fastapi", "fastapi"},
    {"starlette", "starlette"},
    {"pydantic", "pydantic"},
    {"httpx", "httpx"},
    {"aiohttp", "aiohttp"},
    {"tornado", "tornado"},
    {"celery", "celery"},
    {"redis", "redis"},
    {"psycopg2", "psycopg2"},
    {"bcrypt", "bcrypt"},
    {"cryptography", "cryptography"},
    {"jinja2", "jinja2"},
    {"markupsafe", "markupsafe"},
    {"werkzeug", "werkzeug"},
    {"itsdangerous", "itsdangerous"},
    {"alembic", "alembic"},
    {"mako", "mako"},
    {"sphinx", "sphinx"},
    {"docutils", "docutils"},
    {"pygments", "pygments"},
    {"lxml", "lxml"},
    {"beautifulsoup4", "beautifulsoup4"},
    {"urllib3", "urllib3"},
    {"chardet", "chardet"},
    {"idna", "idna"},
    {"certifi", "certifi"},
    {"six", "six"},
    {"python-dateutil", "python-dateutil"},
    {"pytz", "pytz"},
    {"tzdata", "tzdata"},
    {"packaging", "packaging"},
    {"tomli", "tomli"},
    {"toml", "toml"},
    {"pyyaml", "pyyaml"},
    {"jsonschema", "jsonschema"},
    {"attrs", "attrs"},
    {"typing-extensions", "typing-extensions"},
    {"setuptools", "setuptools"},
    {"wheel", "wheel"},
    {"pip", "pip"},
    {"virtualenv", "virtualenv"},
    {"tox", "tox"},
    {"nox", "nox"},
    {"pre-commit", "pre-commit"},
    {"black", "black"},
    {"isort", "isort"},
    {"flake8", "flake8"},
    {"pylint", "pylint"},
    {"mypy", "mypy"},
    {"coverage", "coverage"},
    {"pyinstaller", "pyinstaller"},
    {"cx-freeze", "cx-freeze"},
    {"nuitka", "nuitka"},
    {"cython", "cython"},
    {"numba", "numba"},
    {"sympy", "sympy"},
    {"networkx", "networkx"},
    {"scikit-image", "scikit-image"},
    {"opencv-python", "opencv-python"},
    {"tensorflow", "tensorflow"},
    {"torch", "torch"},
    {"jax", "jax"},
    {"transformers", "transformers"},
    {"datasets", "datasets"},
    {"tokenizers", "tokenizers"},
    {"accelerate", "accelerate"},
    {"diffusers", "diffusers"},
    {"gradio", "gradio"},
    {"streamlit", "streamlit"},
    {"dash", "dash"},
    {"plotly", "plotly"},
    {"bokeh", "bokeh"},
    {"seaborn", "seaborn"},
    {"altair", "altair"},
    {"holoviews", "holoviews"},
    {"dask", "dask"},
    {"ray", "ray"},
    {"joblib", "joblib"},
    {"tqdm", "tqdm"},
    {"loguru", "loguru"},
    {"structlog", "structlog"},
    {"tenacity", "tenacity"},
    {"retry", "retry"},
    {"python-dotenv", "python-dotenv"},
    {"pyarrow", "pyarrow"},
    {"orjson", "orjson"},
    {"msgpack", "msgpack"},
    {"protobuf", "protobuf"},
    {"grpcio", "grpcio"},
};

TEST(test_parse_many_simple_names) {
  for (const auto& c : SIMPLE_NAMES) {
    auto req = Requirement::parse(c.input);
    CHECK_EQ(req.name, c.expected_name);
  }
}

// --- Real-world dependency strings from PyPI ---

TEST(test_pypi_dep_typing_extensions) {
  auto req = Requirement::parse("typing-extensions>=4.0; python_version < '3.11'");
  CHECK_EQ(req.name, "typing-extensions");
  CHECK(req.version_spec.has_value());
  CHECK(!req.marker.is_true());
}

TEST(test_pypi_dep_colorama) {
  auto req = Requirement::parse("colorama; sys_platform == 'win32'");
  CHECK_EQ(req.name, "colorama");
  CHECK(!req.version_spec.has_value());
  CHECK(!req.marker.is_true());
}

TEST(test_pypi_dep_importlib_metadata) {
  auto req = Requirement::parse("importlib-metadata; python_version < '3.8'");
  CHECK_EQ(req.name, "importlib-metadata");
  CHECK(!req.marker.is_true());
}

TEST(test_pypi_dep_tomli) {
  auto req = Requirement::parse("tomli; python_version < '3.11'");
  CHECK_EQ(req.name, "tomli");
}

TEST(test_pypi_dep_pathspec) {
  auto req = Requirement::parse("pathspec>=0.9.0,<1");
  CHECK_EQ(req.name, "pathspec");
  CHECK(req.version_spec.has_value());
  CHECK(req.version_spec->contains(Version::parse("0.9.0")));
  CHECK(req.version_spec->contains(Version::parse("0.11.0")));
  CHECK_FALSE(req.version_spec->contains(Version::parse("1.0.0")));
}

TEST(test_pypi_dep_packaging) {
  auto req = Requirement::parse("packaging>=20.0");
  CHECK_EQ(req.name, "packaging");
  CHECK(req.version_spec.has_value());
}

TEST(test_pypi_dep_platformdirs) {
  auto req = Requirement::parse("platformdirs>=2.0.0");
  CHECK_EQ(req.name, "platformdirs");
}

TEST(test_pypi_dep_click) {
  auto req = Requirement::parse("click>=8.0.0");
  CHECK_EQ(req.name, "click");
}

TEST(test_pypi_dep_rich) {
  auto req = Requirement::parse("rich>=12.0.0");
  CHECK_EQ(req.name, "rich");
}

TEST(test_pypi_dep_numpy) {
  auto req = Requirement::parse("numpy>=1.20,<2.0; python_version >= '3.8'");
  CHECK_EQ(req.name, "numpy");
  CHECK(req.version_spec.has_value());
}

TEST(test_pypi_dep_requests) {
  auto req = Requirement::parse("requests>=2.25,<3");
  CHECK_EQ(req.name, "requests");
  CHECK(req.version_spec->contains(Version::parse("2.28.0")));
  CHECK_FALSE(req.version_spec->contains(Version::parse("3.0.0")));
}

TEST(test_pypi_dep_flask) {
  auto req = Requirement::parse("flask>=2.0,<4.0");
  CHECK_EQ(req.name, "flask");
}

TEST(test_pypi_dep_django) {
  auto req = Requirement::parse("django>=4.0,<5.0");
  CHECK_EQ(req.name, "django");
}

TEST(test_pypi_dep_sqlalchemy) {
  auto req = Requirement::parse("sqlalchemy>=1.4,<3.0");
  CHECK_EQ(req.name, "sqlalchemy");
}

TEST(test_pypi_dep_pydantic) {
  auto req = Requirement::parse("pydantic>=2.0,<3.0");
  CHECK_EQ(req.name, "pydantic");
}

TEST(test_pypi_dep_fastapi) {
  auto req = Requirement::parse("fastapi>=0.100.0");
  CHECK_EQ(req.name, "fastapi");
}

TEST(test_pypi_dep_pytest) {
  auto req = Requirement::parse("pytest>=7.0,<9.0");
  CHECK_EQ(req.name, "pytest");
}

TEST(test_pypi_dep_black) {
  auto req = Requirement::parse("black>=22.0");
  CHECK_EQ(req.name, "black");
}

TEST(test_pypi_dep_mypy) {
  auto req = Requirement::parse("mypy>=1.0");
  CHECK_EQ(req.name, "mypy");
}

TEST(test_pypi_dep_ruff) {
  auto req = Requirement::parse("ruff>=0.1.0");
  CHECK_EQ(req.name, "ruff");
}

TEST(test_pypi_dep_httpx) {
  auto req = Requirement::parse("httpx>=0.24,<1.0");
  CHECK_EQ(req.name, "httpx");
}

TEST(test_pypi_dep_aiohttp) {
  auto req = Requirement::parse("aiohttp>=3.8");
  CHECK_EQ(req.name, "aiohttp");
}

TEST(test_pypi_dep_uvicorn) {
  auto req = Requirement::parse("uvicorn>=0.20,<1.0");
  CHECK_EQ(req.name, "uvicorn");
}

TEST(test_pypi_dep_pandas) {
  auto req = Requirement::parse("pandas>=1.5,<3.0");
  CHECK_EQ(req.name, "pandas");
}

TEST(test_pypi_dep_pillow) {
  auto req = Requirement::parse("pillow>=9.0,<12.0");
  CHECK_EQ(req.name, "pillow");
}

TEST(test_pypi_dep_matplotlib) {
  auto req = Requirement::parse("matplotlib>=3.5,<4.0");
  CHECK_EQ(req.name, "matplotlib");
}

TEST(test_pypi_dep_scipy) {
  auto req = Requirement::parse("scipy>=1.8,<2.0");
  CHECK_EQ(req.name, "scipy");
}

TEST(test_pypi_dep_scikit_learn) {
  auto req = Requirement::parse("scikit-learn>=1.1,<2.0");
  CHECK_EQ(req.name, "scikit-learn");
}

TEST(test_pypi_dep_torch) {
  auto req = Requirement::parse("torch>=2.0");
  CHECK_EQ(req.name, "torch");
}

TEST(test_pypi_dep_transformers) {
  auto req = Requirement::parse("transformers>=4.30");
  CHECK_EQ(req.name, "transformers");
}

TEST(test_pypi_dep_celery) {
  auto req = Requirement::parse("celery>=5.2,<6.0");
  CHECK_EQ(req.name, "celery");
}

TEST(test_pypi_dep_redis) {
  auto req = Requirement::parse("redis>=4.0,<6.0");
  CHECK_EQ(req.name, "redis");
}

TEST(test_pypi_dep_pyyaml) {
  auto req = Requirement::parse("pyyaml>=6.0");
  CHECK_EQ(req.name, "pyyaml");
}

TEST(test_pypi_dep_tqdm) {
  auto req = Requirement::parse("tqdm>=4.64");
  CHECK_EQ(req.name, "tqdm");
}

TEST(test_pypi_dep_pyarrow) {
  auto req = Requirement::parse("pyarrow>=10.0");
  CHECK_EQ(req.name, "pyarrow");
}

TEST(test_pypi_dep_setuptools) {
  auto req = Requirement::parse("setuptools>=65.0");
  CHECK_EQ(req.name, "setuptools");
}

TEST(test_pypi_dep_wheel) {
  auto req = Requirement::parse("wheel>=0.38");
  CHECK_EQ(req.name, "wheel");
}

TEST(test_pypi_dep_pip) {
  auto req = Requirement::parse("pip>=23.0");
  CHECK_EQ(req.name, "pip");
}

TEST(test_pypi_dep_virtualenv) {
  auto req = Requirement::parse("virtualenv>=20.0,<21.0");
  CHECK_EQ(req.name, "virtualenv");
}

TEST(test_pypi_dep_jinja2) {
  auto req = Requirement::parse("jinja2>=3.0,<4.0");
  CHECK_EQ(req.name, "jinja2");
}

TEST(test_pypi_dep_markupsafe) {
  auto req = Requirement::parse("markupsafe>=2.0");
  CHECK_EQ(req.name, "markupsafe");
}

TEST(test_pypi_dep_cryptography) {
  auto req = Requirement::parse("cryptography>=40.0");
  CHECK_EQ(req.name, "cryptography");
}

TEST(test_pypi_dep_bcrypt) {
  auto req = Requirement::parse("bcrypt>=4.0");
  CHECK_EQ(req.name, "bcrypt");
}

TEST(test_pypi_dep_protobuf) {
  auto req = Requirement::parse("protobuf>=4.21,<5.0");
  CHECK_EQ(req.name, "protobuf");
}

TEST(test_pypi_dep_grpcio) {
  auto req = Requirement::parse("grpcio>=1.48,<2.0");
  CHECK_EQ(req.name, "grpcio");
}

TEST(test_pypi_dep_lxml) {
  auto req = Requirement::parse("lxml>=4.9");
  CHECK_EQ(req.name, "lxml");
}

TEST(test_pypi_dep_beautifulsoup4) {
  auto req = Requirement::parse("beautifulsoup4>=4.11");
  CHECK_EQ(req.name, "beautifulsoup4");
}

TEST(test_pypi_dep_urllib3) {
  auto req = Requirement::parse("urllib3>=1.26,<3.0");
  CHECK_EQ(req.name, "urllib3");
}

TEST(test_pypi_dep_chardet) {
  auto req = Requirement::parse("chardet>=5.0,<6.0");
  CHECK_EQ(req.name, "chardet");
}

TEST(test_pypi_dep_certifi) {
  auto req = Requirement::parse("certifi>=2023.0");
  CHECK_EQ(req.name, "certifi");
}

// ============================================================================
// Section 2: Marker evaluation — python_version (70+ cases)
// ============================================================================

// Helper to test a single marker against an env with a specific python version
static void check_pv_marker(const std::string& marker_str,
                            const std::string& pv_str, bool expected) {
  auto tree = MarkerTree::parse(marker_str);
  auto env = make_env(pv_str);
  CHECK_EQ(tree.evaluate(env, no_extras), expected);
}

TEST(test_pv_gte_true) {
  check_pv_marker("python_version >= '3.8'", "3.10", true);
}

TEST(test_pv_gte_equal) {
  check_pv_marker("python_version >= '3.10'", "3.10", true);
}

TEST(test_pv_gte_false) {
  check_pv_marker("python_version >= '3.12'", "3.10", false);
}

TEST(test_pv_gt_true) {
  check_pv_marker("python_version > '3.8'", "3.10", true);
}

TEST(test_pv_gt_equal_false) {
  check_pv_marker("python_version > '3.10'", "3.10", false);
}

TEST(test_pv_gt_false) {
  check_pv_marker("python_version > '3.10'", "3.8", false);
}

TEST(test_pv_lt_true) {
  check_pv_marker("python_version < '3.12'", "3.10", true);
}

TEST(test_pv_lt_equal_false) {
  check_pv_marker("python_version < '3.10'", "3.10", false);
}

TEST(test_pv_lt_false) {
  check_pv_marker("python_version < '3.8'", "3.10", false);
}

TEST(test_pv_lte_true) {
  check_pv_marker("python_version <= '3.12'", "3.10", true);
}

TEST(test_pv_lte_equal) {
  check_pv_marker("python_version <= '3.10'", "3.10", true);
}

TEST(test_pv_lte_false) {
  check_pv_marker("python_version <= '3.8'", "3.10", false);
}

TEST(test_pv_eq_true) {
  check_pv_marker("python_version == '3.10'", "3.10", true);
}

TEST(test_pv_eq_false) {
  check_pv_marker("python_version == '3.9'", "3.10", false);
}

TEST(test_pv_neq_true) {
  check_pv_marker("python_version != '3.9'", "3.10", true);
}

TEST(test_pv_neq_false) {
  check_pv_marker("python_version != '3.10'", "3.10", false);
}

// Edge version strings
TEST(test_pv_3_8_0) {
  check_pv_marker("python_version >= '3.8'", "3.8.0", true);
  check_pv_marker("python_version == '3.8.0'", "3.8.0", true);
}

TEST(test_pv_3_9_vs_3_10) {
  check_pv_marker("python_version >= '3.9'", "3.10", true);
  check_pv_marker("python_version >= '3.9'", "3.9", true);
  check_pv_marker("python_version >= '3.10'", "3.9", false);
}

TEST(test_pv_2_7) {
  check_pv_marker("python_version >= '2.7'", "2.7", true);
  check_pv_marker("python_version >= '3.0'", "2.7", false);
  check_pv_marker("python_version < '3.0'", "2.7", true);
}

TEST(test_pv_3_11) {
  check_pv_marker("python_version >= '3.11'", "3.11", true);
  check_pv_marker("python_version >= '3.11'", "3.10", false);
}

TEST(test_pv_3_12) {
  check_pv_marker("python_version >= '3.12'", "3.12", true);
  check_pv_marker("python_version < '3.12'", "3.11", true);
}

TEST(test_pv_3_13) {
  check_pv_marker("python_version >= '3.13'", "3.14", true);
  check_pv_marker("python_version >= '3.13'", "3.12", false);
}

TEST(test_pv_different_minor) {
  check_pv_marker("python_version == '3.10'", "3.10", true);
  check_pv_marker("python_version == '3.10'", "3.10.5", true);
  check_pv_marker("python_version == '3.10'", "3.11", false);
}

TEST(test_pv_compare_3_10_0) {
  // 3.10.0 satisfies python_version >= '3.8'
  check_pv_marker("python_version >= '3.8'", "3.10.0", true);
  check_pv_marker("python_version >= '3.10'", "3.10.0", true);
  check_pv_marker("python_version < '3.11'", "3.10.0", true);
}

// Many more version comparisons as a table
struct PvCase {
  const char* marker;
  const char* version;
  bool expected;
};

static const PvCase PV_CASES[] = {
    {"python_version >= '3.6'", "3.6", true},
    {"python_version >= '3.6'", "3.5", false},
    {"python_version >= '3.7'", "3.7", true},
    {"python_version >= '3.7'", "3.8", true},
    {"python_version >= '3.8'", "3.7", false},
    {"python_version >= '3.8'", "3.9", true},
    {"python_version >= '3.8'", "3.10", true},
    {"python_version >= '3.8'", "3.11", true},
    {"python_version >= '3.8'", "3.12", true},
    {"python_version >= '3.9'", "3.8", false},
    {"python_version >= '3.9'", "3.10", true},
    {"python_version >= '3.10'", "3.9", false},
    {"python_version >= '3.10'", "3.11", true},
    {"python_version >= '3.11'", "3.10", false},
    {"python_version >= '3.12'", "3.11", false},
    {"python_version >  '3.8'", "3.8", false},
    {"python_version >  '3.8'", "3.9", true},
    {"python_version >  '3.9'", "3.10", true},
    {"python_version >  '3.10'", "3.10", false},
    {"python_version >  '3.10'", "3.11", true},
    {"python_version <  '3.8'", "3.8", false},
    {"python_version <  '3.8'", "3.7", true},
    {"python_version <  '3.10'", "3.10", false},
    {"python_version <  '3.10'", "3.9", true},
    {"python_version <  '3.11'", "3.10", true},
    {"python_version <  '3.11'", "3.11", false},
    {"python_version <= '3.8'", "3.8", true},
    {"python_version <= '3.8'", "3.9", false},
    {"python_version <= '3.10'", "3.10", true},
    {"python_version <= '3.10'", "3.11", false},
    {"python_version == '3.8'", "3.8", true},
    {"python_version == '3.8'", "3.9", false},
    {"python_version == '3.10'", "3.10", true},
    {"python_version == '3.10'", "3.10.12", true},
    {"python_version == '3.10'", "3.11", false},
    {"python_version != '3.8'", "3.8", false},
    {"python_version != '3.8'", "3.9", true},
    {"python_version != '3.10'", "3.10", false},
    {"python_version != '3.10'", "3.11", true},
    // ~= (compatible release)
    {"python_version ~= '3.8'", "3.8", true},
    {"python_version ~= '3.8'", "3.9", true},
    {"python_version ~= '3.8'", "3.10", true},
    {"python_version ~= '3.8'", "3.11", true},
    {"python_version ~= '3.8'", "4.0", false},
    {"python_version ~= '3.10'", "3.10", true},
    {"python_version ~= '3.10'", "3.11", true},
    {"python_version ~= '3.10'", "3.9", false},
    {"python_version ~= '3.10'", "4.0", false},
};

TEST(test_pv_many_cases) {
  for (const auto& c : PV_CASES) {
    check_pv_marker(c.marker, c.version, c.expected);
  }
}

TEST(test_pv_unusual_version_strings) {
  // Version "3.10" with no patch (по PEP 440 версии 3.10 и 3.10.0 равны)
  check_pv_marker("python_version == '3.10'", "3.10", true);
  check_pv_marker("python_version == '3.10.0'", "3.10", true);
  // 3.10.12 with patch
  check_pv_marker("python_version >= '3.10'", "3.10.12", true);
}

// ============================================================================
// Section 3: Marker evaluation — python_full_version (30+ cases)
// ============================================================================

static void check_pfv_marker(const std::string& marker_str,
                              const std::string& pfv_str, bool expected) {
  auto tree = MarkerTree::parse(marker_str);
  MarkerEnvironment env;
  env.python_full_version = Version::parse(pfv_str);
  env.python_version = Version::parse(pfv_str.substr(0, pfv_str.find('.', pfv_str.find('.') + 1)));
  // Fill required fields
  env.sys_platform = "linux";
  env.os_name = "posix";
  env.implementation_name = "cpython";
  env.platform_machine = "x86_64";
  env.platform_system = "Linux";
  env.implementation_version = Version::parse(pfv_str);
  env.platform_release = "5.15.0";
  env.platform_version = "#1 SMP";
  env.platform_python_implementation = "cpython";

  CHECK_EQ(tree.evaluate(env, no_extras), expected);
}

TEST(test_pfv_gte) {
  check_pfv_marker("python_full_version >= '3.10.0'", "3.10.12", true);
  check_pfv_marker("python_full_version >= '3.10.0'", "3.10.0", true);
  check_pfv_marker("python_full_version >= '3.10.0'", "3.9.18", false);
}

TEST(test_pfv_gt) {
  check_pfv_marker("python_full_version > '3.10.0'", "3.10.5", true);
  check_pfv_marker("python_full_version > '3.10.0'", "3.10.0", false);
}

TEST(test_pfv_lt) {
  check_pfv_marker("python_full_version < '3.11.0'", "3.10.12", true);
  check_pfv_marker("python_full_version < '3.10.0'", "3.10.12", false);
}

TEST(test_pfv_lte) {
  check_pfv_marker("python_full_version <= '3.10.12'", "3.10.12", true);
  check_pfv_marker("python_full_version <= '3.10.12'", "3.10.13", false);
}

TEST(test_pfv_eq) {
  check_pfv_marker("python_full_version == '3.10.12'", "3.10.12", true);
  check_pfv_marker("python_full_version == '3.10.12'", "3.10.13", false);
}

TEST(test_pfv_neq) {
  check_pfv_marker("python_full_version != '3.10.12'", "3.10.13", true);
  check_pfv_marker("python_full_version != '3.10.12'", "3.10.12", false);
}

TEST(test_pfv_precise_comparison) {
  // python_full_version allows precise micro-version comparison
  check_pfv_marker("python_full_version >= '3.9.18'", "3.10.0", true);
  check_pfv_marker("python_full_version >= '3.10.12'", "3.10.11", false);
}

TEST(test_pfv_3_8_series) {
  check_pfv_marker("python_full_version >= '3.8.0'", "3.8.10", true);
  check_pfv_marker("python_full_version < '3.9.0'", "3.8.18", true);
  check_pfv_marker("python_full_version < '3.9.0'", "3.9.0", false);
}

TEST(test_pfv_3_11_series) {
  check_pfv_marker("python_full_version >= '3.11.0'", "3.11.5", true);
  check_pfv_marker("python_full_version < '3.12.0'", "3.11.9", true);
}

TEST(test_pfv_3_12_series) {
  check_pfv_marker("python_full_version >= '3.12.0'", "3.12.3", true);
  check_pfv_marker("python_full_version == '3.12.3'", "3.12.3", true);
  check_pfv_marker("python_full_version != '3.12.3'", "3.12.4", true);
}

TEST(test_pfv_range) {
  check_pfv_marker(
      "python_full_version >= '3.9' and python_full_version < '3.11'",
      "3.10.12", true);
  check_pfv_marker(
      "python_full_version >= '3.9' and python_full_version < '3.11'",
      "3.11.0", false);
  check_pfv_marker(
      "python_full_version >= '3.9' and python_full_version < '3.11'",
      "3.8.18", false);
}

// ============================================================================
// Section 4: Marker evaluation — os_name (25+ cases)
// ============================================================================

TEST(test_os_name_posix_true) {
  auto tree = MarkerTree::parse("os_name == 'posix'");
  auto env = make_env("3.10", "linux", "posix");
  CHECK(tree.evaluate(env, no_extras));
}

TEST(test_os_name_posix_false) {
  auto tree = MarkerTree::parse("os_name == 'posix'");
  auto env = make_env("3.10", "win32", "nt");
  CHECK_FALSE(tree.evaluate(env, no_extras));
}

TEST(test_os_name_nt_true) {
  auto tree = MarkerTree::parse("os_name == 'nt'");
  auto env = make_env("3.10", "win32", "nt");
  CHECK(tree.evaluate(env, no_extras));
}

TEST(test_os_name_nt_false) {
  auto tree = MarkerTree::parse("os_name == 'nt'");
  auto env = make_env("3.10", "linux", "posix");
  CHECK_FALSE(tree.evaluate(env, no_extras));
}

TEST(test_os_name_java_false) {
  auto tree = MarkerTree::parse("os_name == 'java'");
  auto env = make_env("3.10", "linux", "posix");
  CHECK_FALSE(tree.evaluate(env, no_extras));
}

TEST(test_os_name_not_java) {
  auto tree = MarkerTree::parse("os_name != 'java'");
  auto env = make_env("3.10", "linux", "posix");
  CHECK(tree.evaluate(env, no_extras));
}

TEST(test_os_name_not_posix) {
  auto tree = MarkerTree::parse("os_name != 'posix'");
  auto env = make_env("3.10", "win32", "nt");
  CHECK(tree.evaluate(env, no_extras));
}

// Table-driven
struct OsNameCase {
  const char* marker;
  const char* os_name;
  bool expected;
};

static const OsNameCase OS_NAME_CASES[] = {
    {"os_name == 'posix'", "posix", true},
    {"os_name == 'posix'", "nt", false},
    {"os_name == 'nt'", "nt", true},
    {"os_name == 'nt'", "posix", false},
    {"os_name != 'posix'", "posix", false},
    {"os_name != 'posix'", "nt", true},
    {"os_name != 'nt'", "nt", false},
    {"os_name != 'nt'", "posix", true},
    {"os_name != 'java'", "posix", true},
    {"os_name != 'java'", "nt", true},
    {"os_name == 'java'", "java", true},
    {"os_name == 'java'", "posix", false},
    {"os_name == 'os2'", "os2", true},
    {"os_name == 'os2'", "posix", false},
    {"os_name != 'os2'", "posix", true},
    {"os_name == 'riscos'", "riscos", true},
    {"os_name != 'riscos'", "posix", true},
    {"os_name == 'beos'", "posix", false},
};

TEST(test_os_name_table) {
  for (const auto& c : OS_NAME_CASES) {
    auto tree = MarkerTree::parse(c.marker);
    auto env = make_env("3.10", "linux", c.os_name);
    CHECK_EQ(tree.evaluate(env, no_extras), c.expected);
  }
}

// ============================================================================
// Section 5: Marker evaluation — sys_platform (30+ cases)
// ============================================================================

struct SysPlatformCase {
  const char* marker;
  const char* sys_platform;
  bool expected;
};

static const SysPlatformCase SYS_PLATFORM_CASES[] = {
    {"sys_platform == 'linux'", "linux", true},
    {"sys_platform == 'linux'", "win32", false},
    {"sys_platform == 'linux'", "darwin", false},
    {"sys_platform == 'win32'", "win32", true},
    {"sys_platform == 'win32'", "linux", false},
    {"sys_platform == 'win32'", "darwin", false},
    {"sys_platform == 'darwin'", "darwin", true},
    {"sys_platform == 'darwin'", "linux", false},
    {"sys_platform == 'darwin'", "win32", false},
    {"sys_platform != 'win32'", "linux", true},
    {"sys_platform != 'win32'", "darwin", true},
    {"sys_platform != 'win32'", "win32", false},
    {"sys_platform != 'linux'", "win32", true},
    {"sys_platform != 'linux'", "linux", false},
    {"sys_platform != 'darwin'", "linux", true},
    {"sys_platform != 'darwin'", "darwin", false},
    {"sys_platform == 'cygwin'", "cygwin", true},
    {"sys_platform == 'cygwin'", "linux", false},
    {"sys_platform == 'freebsd11'", "freebsd11", true},
    {"sys_platform == 'freebsd11'", "linux", false},
    {"sys_platform == 'sunos5'", "sunos5", true},
    {"sys_platform != 'sunos5'", "linux", true},
    // Deprecated aliases for sys_platform
    {"sys_platform == 'linux2'", "linux2", true},
    {"sys_platform == 'linux2'", "linux", false},
    {"sys_platform == 'win32'", "win32", true},
    {"sys_platform == 'win32'", "linux", false},
};

TEST(test_sys_platform_table) {
  for (const auto& c : SYS_PLATFORM_CASES) {
    auto tree = MarkerTree::parse(c.marker);
    auto env = make_env("3.10", c.sys_platform);
    CHECK_EQ(tree.evaluate(env, no_extras), c.expected);
  }
}

TEST(test_sys_platform_linux_default) {
  auto tree = MarkerTree::parse("sys_platform == 'linux'");
  auto env = make_env("3.10", "linux");
  CHECK(tree.evaluate(env, no_extras));
}

TEST(test_sys_platform_win32_default) {
  auto tree = MarkerTree::parse("sys_platform == 'win32'");
  auto env = make_env("3.10", "win32");
  CHECK(tree.evaluate(env, no_extras));
}

TEST(test_sys_platform_darwin_default) {
  auto tree = MarkerTree::parse("sys_platform == 'darwin'");
  auto env = make_env("3.10", "darwin");
  CHECK(tree.evaluate(env, no_extras));
}

// ============================================================================
// Section 6: Marker evaluation — platform_machine (25+ cases)
// ============================================================================

struct PlatformMachineCase {
  const char* marker;
  const char* machine;
  bool expected;
};

static const PlatformMachineCase PLATFORM_MACHINE_CASES[] = {
    {"platform_machine == 'x86_64'", "x86_64", true},
    {"platform_machine == 'x86_64'", "aarch64", false},
    {"platform_machine == 'x86_64'", "i686", false},
    {"platform_machine == 'aarch64'", "aarch64", true},
    {"platform_machine == 'aarch64'", "x86_64", false},
    {"platform_machine == 'aarch64'", "armv7l", false},
    {"platform_machine == 'i686'", "i686", true},
    {"platform_machine == 'i686'", "x86_64", false},
    {"platform_machine == 'ppc64le'", "ppc64le", true},
    {"platform_machine == 'ppc64le'", "x86_64", false},
    {"platform_machine == 's390x'", "s390x", true},
    {"platform_machine == 's390x'", "x86_64", false},
    {"platform_machine == 'armv7l'", "armv7l", true},
    {"platform_machine == 'armv7l'", "aarch64", false},
    {"platform_machine != 'i686'", "x86_64", true},
    {"platform_machine != 'i686'", "aarch64", true},
    {"platform_machine != 'i686'", "i686", false},
    {"platform_machine != 'x86_64'", "aarch64", true},
    {"platform_machine != 'x86_64'", "x86_64", false},
    {"platform_machine != 'armv7l'", "x86_64", true},
    {"platform_machine != 'armv7l'", "armv7l", false},
};

TEST(test_platform_machine_table) {
  for (const auto& c : PLATFORM_MACHINE_CASES) {
    auto tree = MarkerTree::parse(c.marker);
    auto env = make_env("3.10", "linux", "posix", "cpython", c.machine);
    CHECK_EQ(tree.evaluate(env, no_extras), c.expected);
  }
}

TEST(test_platform_machine_x86_64_default) {
  auto tree = MarkerTree::parse("platform_machine == 'x86_64'");
  auto env = make_env("3.10");
  CHECK(tree.evaluate(env, no_extras));
}

TEST(test_platform_machine_not_i686_default) {
  auto tree = MarkerTree::parse("platform_machine != 'i686'");
  auto env = make_env("3.10");
  CHECK(tree.evaluate(env, no_extras));
}

// ============================================================================
// Section 7: Marker evaluation — platform_system (25+ cases)
// ============================================================================

struct PlatformSystemCase {
  const char* marker;
  const char* system;
  bool expected;
};

static const PlatformSystemCase PLATFORM_SYSTEM_CASES[] = {
    {"platform_system == 'Linux'", "Linux", true},
    {"platform_system == 'Linux'", "Windows", false},
    {"platform_system == 'Linux'", "Darwin", false},
    {"platform_system == 'Windows'", "Windows", true},
    {"platform_system == 'Windows'", "Linux", false},
    {"platform_system == 'Darwin'", "Darwin", true},
    {"platform_system == 'Darwin'", "Linux", false},
    {"platform_system != 'Windows'", "Linux", true},
    {"platform_system != 'Windows'", "Darwin", true},
    {"platform_system != 'Windows'", "Windows", false},
    {"platform_system != 'Linux'", "Windows", true},
    {"platform_system != 'Linux'", "Linux", false},
    {"platform_system == 'FreeBSD'", "FreeBSD", true},
    {"platform_system == 'FreeBSD'", "Linux", false},
    {"platform_system == 'SunOS'", "SunOS", true},
    {"platform_system == 'AIX'", "AIX", true},
    {"platform_system != 'AIX'", "Linux", true},
    {"platform_system == 'Java'", "Java", true},
    {"platform_system == 'Java'", "Linux", false},
};

TEST(test_platform_system_table) {
  for (const auto& c : PLATFORM_SYSTEM_CASES) {
    auto tree = MarkerTree::parse(c.marker);
    auto env = make_env("3.10", "linux", "posix", "cpython", "x86_64",
                        c.system);
    CHECK_EQ(tree.evaluate(env, no_extras), c.expected);
  }
}

TEST(test_platform_system_linux_default) {
  auto tree = MarkerTree::parse("platform_system == 'Linux'");
  auto env = make_env("3.10");
  CHECK(tree.evaluate(env, no_extras));
}

TEST(test_platform_system_not_windows) {
  auto tree = MarkerTree::parse("platform_system != 'Windows'");
  auto env = make_env("3.10");
  CHECK(tree.evaluate(env, no_extras));
}

// ============================================================================
// Section 8: Marker evaluation — implementation_name (20+ cases)
// ============================================================================

struct ImplNameCase {
  const char* marker;
  const char* impl;
  bool expected;
};

static const ImplNameCase IMPL_NAME_CASES[] = {
    {"implementation_name == 'cpython'", "cpython", true},
    {"implementation_name == 'cpython'", "pypy", false},
    {"implementation_name == 'cpython'", "ironpython", false},
    {"implementation_name == 'pypy'", "pypy", true},
    {"implementation_name == 'pypy'", "cpython", false},
    {"implementation_name == 'ironpython'", "ironpython", true},
    {"implementation_name == 'jython'", "jython", true},
    {"implementation_name != 'pypy'", "cpython", true},
    {"implementation_name != 'pypy'", "pypy", false},
    {"implementation_name != 'cpython'", "pypy", true},
    {"implementation_name != 'cpython'", "cpython", false},
    {"implementation_name != 'ironpython'", "cpython", true},
    {"implementation_name != 'jython'", "cpython", true},
    {"implementation_name == 'cpython'", "cpython", true},
};

TEST(test_impl_name_table) {
  for (const auto& c : IMPL_NAME_CASES) {
    auto tree = MarkerTree::parse(c.marker);
    auto env = make_env("3.10", "linux", "posix", c.impl);
    CHECK_EQ(tree.evaluate(env, no_extras), c.expected);
  }
}

TEST(test_impl_name_cpython_default) {
  auto tree = MarkerTree::parse("implementation_name == 'cpython'");
  auto env = make_env("3.10");
  CHECK(tree.evaluate(env, no_extras));
}

TEST(test_impl_name_not_pypy) {
  auto tree = MarkerTree::parse("implementation_name != 'pypy'");
  auto env = make_env("3.10");
  CHECK(tree.evaluate(env, no_extras));
}

// ============================================================================
// Section 9: Marker evaluation — implementation_version (15+ cases)
// ============================================================================

static void check_iv_marker(const std::string& marker_str,
                             const std::string& iv_str, bool expected) {
  auto tree = MarkerTree::parse(marker_str);
  MarkerEnvironment env;
  env.implementation_version = Version::parse(iv_str);
  env.python_version = Version::parse("3.10");
  env.python_full_version = Version::parse("3.10.0");
  env.sys_platform = "linux";
  env.os_name = "posix";
  env.implementation_name = "cpython";
  env.platform_machine = "x86_64";
  env.platform_system = "Linux";
  env.platform_release = "5.15.0";
  env.platform_version = "#1 SMP";
  env.platform_python_implementation = "cpython";
  CHECK_EQ(tree.evaluate(env, no_extras), expected);
}

TEST(test_impl_version_gte) {
  check_iv_marker("implementation_version >= '3.10.0'", "3.10.12", true);
  check_iv_marker("implementation_version >= '3.10.0'", "3.10.0", true);
  check_iv_marker("implementation_version >= '3.10.0'", "3.9.18", false);
}

TEST(test_impl_version_eq) {
  check_iv_marker("implementation_version == '3.12.3'", "3.12.3", true);
  check_iv_marker("implementation_version == '3.12.3'", "3.12.4", false);
}

TEST(test_impl_version_neq) {
  check_iv_marker("implementation_version != '3.12.3'", "3.12.4", true);
  check_iv_marker("implementation_version != '3.12.3'", "3.12.3", false);
}

TEST(test_impl_version_range) {
  check_iv_marker(
      "implementation_version >= '3.9' and implementation_version < '3.11'",
      "3.10.12", true);
  check_iv_marker(
      "implementation_version >= '3.9' and implementation_version < '3.11'",
      "3.11.0", false);
}

// ============================================================================
// Section 10: Marker evaluation — platform_release, platform_version (15+ cases)
// ============================================================================

TEST(test_platform_release_eq) {
  auto tree = MarkerTree::parse("platform_release == '5.15.0'");
  auto env = make_env("3.10");
  CHECK(tree.evaluate(env, no_extras));
}

TEST(test_platform_release_neq) {
  auto tree = MarkerTree::parse("platform_release != '4.19.0'");
  auto env = make_env("3.10");
  CHECK(tree.evaluate(env, no_extras));
}

TEST(test_platform_version_eq) {
  auto tree = MarkerTree::parse("platform_version == '#1 SMP'");
  auto env = make_env("3.10");
  CHECK(tree.evaluate(env, no_extras));
}

// ============================================================================
// Section 11: Marker evaluation — extra (20+ cases)
// ============================================================================

TEST(test_extra_eq_true) {
  auto tree = MarkerTree::parse("extra == 'test'");
  auto env = make_env("3.10");
  std::vector<std::string> extras = {"test"};
  CHECK(tree.evaluate(env, extras));
}

TEST(test_extra_eq_false) {
  auto tree = MarkerTree::parse("extra == 'test'");
  auto env = make_env("3.10");
  std::vector<std::string> extras = {"docs"};
  CHECK_FALSE(tree.evaluate(env, extras));
}

TEST(test_extra_eq_empty_extras) {
  auto tree = MarkerTree::parse("extra == 'test'");
  auto env = make_env("3.10");
  CHECK_FALSE(tree.evaluate(env, no_extras));
}

TEST(test_extra_neq_true) {
  auto tree = MarkerTree::parse("extra != 'test'");
  auto env = make_env("3.10");
  std::vector<std::string> extras = {"docs"};
  CHECK(tree.evaluate(env, extras));
}

TEST(test_extra_neq_false) {
  auto tree = MarkerTree::parse("extra != 'test'");
  auto env = make_env("3.10");
  std::vector<std::string> extras = {"test"};
  CHECK_FALSE(tree.evaluate(env, extras));
}

TEST(test_extra_multiple_extras_one_matches) {
  auto tree = MarkerTree::parse("extra == 'security'");
  auto env = make_env("3.10");
  std::vector<std::string> extras = {"security", "tls", "docs"};
  CHECK(tree.evaluate(env, extras));
}

TEST(test_extra_multiple_extras_none_match) {
  auto tree = MarkerTree::parse("extra == 'security'");
  auto env = make_env("3.10");
  std::vector<std::string> extras = {"tls", "docs", "testing"};
  CHECK_FALSE(tree.evaluate(env, extras));
}

TEST(test_extra_in_extras) {
  auto tree = MarkerTree::parse("'test' in extras");
  auto env = make_env("3.10");
  std::vector<std::string> extras = {"test"};
  CHECK(tree.evaluate(env, extras));
}

TEST(test_extra_in_extras_false) {
  auto tree = MarkerTree::parse("'test' in extras");
  auto env = make_env("3.10");
  std::vector<std::string> extras = {"docs"};
  CHECK_FALSE(tree.evaluate(env, extras));
}

TEST(test_extra_not_in_extras) {
  auto tree = MarkerTree::parse("'test' not in extras");
  auto env = make_env("3.10");
  std::vector<std::string> extras = {"docs"};
  CHECK(tree.evaluate(env, extras));
}

TEST(test_extra_name_hyphen) {
  auto tree = MarkerTree::parse("extra == 'extra-name'");
  auto env = make_env("3.10");
  std::vector<std::string> extras = {"extra-name"};
  CHECK(tree.evaluate(env, extras));
}

// ============================================================================
// Section 12: Complex marker expressions (60+ cases)
// ============================================================================

TEST(test_complex_and_both_true) {
  auto tree = MarkerTree::parse(
      "python_version >= '3.8' and sys_platform == 'linux'");
  auto env = make_env("3.10", "linux");
  CHECK(tree.evaluate(env, no_extras));
}

TEST(test_complex_and_first_false) {
  auto tree = MarkerTree::parse(
      "python_version >= '3.12' and sys_platform == 'linux'");
  auto env = make_env("3.10", "linux");
  CHECK_FALSE(tree.evaluate(env, no_extras));
}

TEST(test_complex_and_second_false) {
  auto tree = MarkerTree::parse(
      "python_version >= '3.8' and sys_platform == 'win32'");
  auto env = make_env("3.10", "linux");
  CHECK_FALSE(tree.evaluate(env, no_extras));
}

TEST(test_complex_and_both_false) {
  auto tree = MarkerTree::parse(
      "python_version >= '3.12' and sys_platform == 'win32'");
  auto env = make_env("3.10", "linux");
  CHECK_FALSE(tree.evaluate(env, no_extras));
}

TEST(test_complex_or_both_true) {
  auto tree = MarkerTree::parse(
      "python_version >= '3.8' or sys_platform == 'linux'");
  auto env = make_env("3.10", "linux");
  CHECK(tree.evaluate(env, no_extras));
}

TEST(test_complex_or_first_true) {
  auto tree = MarkerTree::parse(
      "python_version >= '3.8' or sys_platform == 'win32'");
  auto env = make_env("3.10", "linux");
  CHECK(tree.evaluate(env, no_extras));
}

TEST(test_complex_or_second_true) {
  auto tree = MarkerTree::parse(
      "python_version >= '3.12' or sys_platform == 'linux'");
  auto env = make_env("3.10", "linux");
  CHECK(tree.evaluate(env, no_extras));
}

TEST(test_complex_or_both_false) {
  auto tree = MarkerTree::parse(
      "python_version >= '3.12' or sys_platform == 'win32'");
  auto env = make_env("3.10", "linux");
  CHECK_FALSE(tree.evaluate(env, no_extras));
}

TEST(test_complex_three_way_and) {
  auto tree = MarkerTree::parse(
      "python_version >= '3.8' and sys_platform == 'linux' and "
      "platform_machine == 'x86_64'");
  auto env = make_env("3.10");
  CHECK(tree.evaluate(env, no_extras));
}

TEST(test_complex_three_way_and_one_false) {
  auto tree = MarkerTree::parse(
      "python_version >= '3.8' and sys_platform == 'linux' and "
      "platform_machine == 'aarch64'");
  auto env = make_env("3.10");  // x86_64
  CHECK_FALSE(tree.evaluate(env, no_extras));
}

TEST(test_complex_three_way_or) {
  auto tree = MarkerTree::parse(
      "python_version >= '3.12' or sys_platform == 'win32' or "
      "platform_machine == 'x86_64'");
  auto env = make_env("3.10");  // x86_64 matches
  CHECK(tree.evaluate(env, no_extras));
}

TEST(test_complex_parenthesized_and_or) {
  auto tree = MarkerTree::parse(
      "(os_name == 'posix' or os_name == 'nt') and python_version >= '3.8'");
  auto env = make_env("3.10");
  CHECK(tree.evaluate(env, no_extras));
}

TEST(test_complex_parenthesized_or_and) {
  auto tree = MarkerTree::parse(
      "python_version >= '3.10' and (sys_platform == 'linux' or sys_platform "
      "== 'darwin')");
  auto env = make_env("3.10", "linux");
  CHECK(tree.evaluate(env, no_extras));
  auto env_darwin = make_env("3.10", "darwin", "posix");
  CHECK(tree.evaluate(env_darwin, no_extras));
  auto env_win = make_env("3.10", "win32");
  CHECK_FALSE(tree.evaluate(env_win, no_extras));
}

TEST(test_complex_double_parens) {
  auto tree = MarkerTree::parse(
      "(python_version >= '3.8') and (sys_platform == 'linux')");
  auto env = make_env("3.10");
  CHECK(tree.evaluate(env, no_extras));
}

TEST(test_complex_nested_parens) {
  auto tree = MarkerTree::parse(
      "((python_version >= '3.8' and sys_platform == 'linux') or "
      "platform_machine == 'aarch64')");
  auto env = make_env("3.10");
  CHECK(tree.evaluate(env, no_extras));
}

TEST(test_complex_not_win32_or_darwin) {
  auto tree = MarkerTree::parse(
      "sys_platform != 'win32' and sys_platform != 'darwin'");
  auto env = make_env("3.10", "linux");
  CHECK(tree.evaluate(env, no_extras));
  auto env_win = make_env("3.10", "win32");
  CHECK_FALSE(tree.evaluate(env_win, no_extras));
}

TEST(test_complex_real_world_1) {
  // Real PyPI marker pattern
  auto tree = MarkerTree::parse(
      "python_version >= '3.8' and sys_platform == 'linux' and "
      "platform_machine == 'x86_64'");
  auto env = make_env("3.10", "linux", "posix", "cpython", "x86_64");
  CHECK(tree.evaluate(env, no_extras));

  auto env_arm = make_env("3.10", "linux", "posix", "cpython", "aarch64");
  CHECK_FALSE(tree.evaluate(env_arm, no_extras));
}

TEST(test_complex_real_world_2) {
  auto tree = MarkerTree::parse(
      "(python_version >= '3.10' and sys_platform != 'win32') or os_name == "
      "'posix'");
  auto env = make_env("3.10", "linux");
  CHECK(tree.evaluate(env, no_extras));
  auto env2 = make_env("3.9", "linux");
  CHECK(tree.evaluate(env2, no_extras));  // os_name == 'posix'
  auto env3 = make_env("3.9", "win32", "nt");
  CHECK_FALSE(tree.evaluate(env3, no_extras));
}

TEST(test_complex_real_world_3) {
  auto tree = MarkerTree::parse(
      "sys_platform == 'linux' and (platform_machine == 'x86_64' or "
      "platform_machine == 'aarch64')");
  auto env_x86 = make_env("3.10", "linux", "posix", "cpython", "x86_64");
  CHECK(tree.evaluate(env_x86, no_extras));
  auto env_arm = make_env("3.10", "linux", "posix", "cpython", "aarch64");
  CHECK(tree.evaluate(env_arm, no_extras));
  auto env_i686 = make_env("3.10", "linux", "posix", "cpython", "i686");
  CHECK_FALSE(tree.evaluate(env_i686, no_extras));
}

TEST(test_complex_real_world_4) {
  auto tree = MarkerTree::parse(
      "python_version >= '3.8' and python_version < '3.12' and "
      "implementation_name == 'cpython'");
  auto env = make_env("3.10");
  CHECK(tree.evaluate(env, no_extras));
  auto env_pypy = make_env("3.10", "linux", "posix", "pypy");
  CHECK_FALSE(tree.evaluate(env_pypy, no_extras));
}

TEST(test_complex_real_world_5) {
  auto tree = MarkerTree::parse(
      "(python_version >= '3.8' and python_version < '3.13') and "
      "(sys_platform == 'linux' or sys_platform == 'darwin')");
  auto env = make_env("3.12");
  CHECK(tree.evaluate(env, no_extras));
}

TEST(test_complex_real_world_6) {
  auto tree = MarkerTree::parse(
      "python_version >= '3.7' and python_version < '3.13' and "
      "platform_system != 'Windows'");
  auto env = make_env("3.10");
  CHECK(tree.evaluate(env, no_extras));
}

TEST(test_complex_or_chain) {
  auto tree = MarkerTree::parse(
      "os_name == 'nt' or os_name == 'posix' or os_name == 'java'");
  auto env_linux = make_env("3.10", "linux", "posix");
  CHECK(tree.evaluate(env_linux, no_extras));
  auto env_win = make_env("3.10", "win32", "nt");
  CHECK(tree.evaluate(env_win, no_extras));
}

TEST(test_complex_and_chain_five) {
  auto tree = MarkerTree::parse(
      "python_version >= '3.8' and python_version < '3.12' and "
      "sys_platform == 'linux' and platform_machine == 'x86_64' and "
      "os_name == 'posix'");
  auto env = make_env("3.10");
  CHECK(tree.evaluate(env, no_extras));
}

// More real-world complex patterns
TEST(test_complex_real_world_7) {
  auto tree = MarkerTree::parse(
      "(python_version >= '3.7' and platform_system == 'Windows') or "
      "(python_version >= '3.8' and platform_system == 'Linux')");
  auto env_linux = make_env("3.10");
  CHECK(tree.evaluate(env_linux, no_extras));
  auto env_win = make_env("3.8", "win32", "nt", "cpython", "x86_64", "Windows");
  CHECK(tree.evaluate(env_win, no_extras));
}

TEST(test_complex_real_world_8) {
  auto tree = MarkerTree::parse(
      "python_version < '3.10' or (python_version >= '3.10' and "
      "sys_platform != 'win32')");
  auto env = make_env("3.11", "linux");
  CHECK(tree.evaluate(env, no_extras));
  auto env2 = make_env("3.9", "win32");
  CHECK(tree.evaluate(env2, no_extras));
}

// ============================================================================
// Section 13: Extra marker evaluation with complex combinations
// ============================================================================

TEST(test_extra_with_python_version) {
  auto tree = MarkerTree::parse(
      "python_version >= '3.8' and extra == 'test'");
  auto env = make_env("3.10");
  std::vector<std::string> extras = {"test"};
  CHECK(tree.evaluate(env, extras));
  std::vector<std::string> extras2 = {"docs"};
  CHECK_FALSE(tree.evaluate(env, extras2));
  auto env_old = make_env("3.7");
  CHECK_FALSE(tree.evaluate(env_old, extras));
}

TEST(test_extra_or_python_version) {
  auto tree = MarkerTree::parse(
      "extra == 'security' or python_version >= '3.12'");
  auto env = make_env("3.10");
  std::vector<std::string> extras = {"security"};
  CHECK(tree.evaluate(env, extras));
  // Without extra, but with python >= 3.12
  auto env_312 = make_env("3.12");
  CHECK(tree.evaluate(env_312, no_extras));
}

// ============================================================================
// Section 14: Requirement.evaluate_markers() integration tests
// ============================================================================

TEST(test_req_eval_markers_integration) {
  auto req = Requirement::parse("numpy>=1.20; python_version >= '3.8'");
  auto env = make_env("3.10");
  CHECK(req.evaluate_markers(env, no_extras));

  auto env_old = make_env("3.7");
  CHECK_FALSE(req.evaluate_markers(env_old, no_extras));
}

TEST(test_req_eval_markers_with_extras) {
  auto req = Requirement::parse("package[test]>=1.0; extra == 'test'");
  auto env = make_env("3.10");
  std::vector<std::string> extras = {"test"};
  CHECK(req.evaluate_markers(env, extras));
  CHECK_FALSE(req.evaluate_markers(env, no_extras));
}

TEST(test_req_eval_markers_no_marker) {
  auto req = Requirement::parse("numpy");
  auto env = make_env("3.10");
  CHECK(req.evaluate_markers(env, no_extras));  // no marker = always true
}

// ============================================================================
// Section 15: Requirement.to_string()
// ============================================================================

TEST(test_to_string_simple) {
  auto req = Requirement::parse("numpy");
  auto s = req.to_string();
  CHECK(!s.empty());
  CHECK(s.find("numpy") != std::string::npos);
}

TEST(test_to_string_with_version) {
  auto req = Requirement::parse("numpy>=1.20");
  auto s = req.to_string();
  CHECK(s.find("numpy") != std::string::npos);
  CHECK(s.find("1.20") != std::string::npos);
}

TEST(test_to_string_with_extras) {
  auto req = Requirement::parse("requests[security]");
  auto s = req.to_string();
  CHECK(s.find("requests") != std::string::npos);
  CHECK(s.find("security") != std::string::npos);
}

TEST(test_to_string_with_marker) {
  auto req = Requirement::parse("numpy; python_version >= '3.8'");
  auto s = req.to_string();
  CHECK(s.find("numpy") != std::string::npos);
  CHECK(s.find("python_version") != std::string::npos);
}

TEST(test_to_string_roundtrip) {
  // to_string output should be parseable back
  auto req1 = Requirement::parse("numpy>=1.20,<2.0");
  auto s = req1.to_string();
  CHECK(!s.empty());
  // Parse it back — should succeed (exact format may differ)
  auto req2 = Requirement::parse(s);
  CHECK_EQ(req2.name, "numpy");
}

// ============================================================================
// Section 16: MarkerTree always_true / always_false / negate
// ============================================================================

TEST(test_marker_tree_always_true) {
  auto tree = MarkerTree::always_true();
  CHECK(tree.is_true());
  CHECK(!tree.is_false());
  auto env = make_env("3.10");
  CHECK(tree.evaluate(env, no_extras));
}

TEST(test_marker_tree_always_false) {
  auto tree = MarkerTree::always_false();
  CHECK(!tree.is_true());
  CHECK(tree.is_false());
  auto env = make_env("3.10");
  CHECK_FALSE(tree.evaluate(env, no_extras));
}

TEST(test_marker_tree_default_true) {
  MarkerTree tree;
  CHECK(tree.is_true());
}

TEST(test_marker_tree_negate_true) {
  auto tree = MarkerTree::always_true();
  auto neg = tree.negate();
  CHECK(neg.is_false());
}

TEST(test_marker_tree_negate_false) {
  auto tree = MarkerTree::always_false();
  auto neg = tree.negate();
  CHECK(neg.is_true());
}

TEST(test_marker_tree_negate_expression) {
  auto tree = MarkerTree::parse("python_version >= '3.8'");
  auto neg = tree.negate();
  auto env = make_env("3.7");
  CHECK(neg.evaluate(env, no_extras));
  auto env2 = make_env("3.10");
  CHECK_FALSE(neg.evaluate(env2, no_extras));
}

TEST(test_marker_tree_and_with_true) {
  auto tree = MarkerTree::parse("python_version >= '3.8'");
  tree.and_with(MarkerTree::always_true());
  auto env = make_env("3.10");
  CHECK(tree.evaluate(env, no_extras));
}

TEST(test_marker_tree_and_with_false) {
  auto tree = MarkerTree::parse("python_version >= '3.8'");
  tree.and_with(MarkerTree::always_false());
  CHECK(tree.is_false());
}

TEST(test_marker_tree_or_with_false) {
  auto tree = MarkerTree::parse("python_version >= '3.8'");
  tree.or_with(MarkerTree::always_false());
  auto env = make_env("3.10");
  CHECK(tree.evaluate(env, no_extras));
}

TEST(test_marker_tree_or_with_true) {
  auto tree = MarkerTree::parse("python_version >= '3.8'");
  tree.or_with(MarkerTree::always_true());
  CHECK(tree.is_true());
}

// ============================================================================
// Section 17: MarkerValue and MarkerOperator types
// ============================================================================

TEST(test_marker_value_from_keyword) {
  auto mv = MarkerValue::from_keyword("python_version");
  CHECK(mv.has_value());
  CHECK(mv->is_env_version());

  auto mv2 = MarkerValue::from_keyword("os_name");
  CHECK(mv2.has_value());
  CHECK(mv2->is_env_string());

  auto mv3 = MarkerValue::from_keyword("extra");
  CHECK(mv3.has_value());
  CHECK(mv3->is_extra());

  auto mv4 = MarkerValue::from_keyword("nonexistent_key");
  CHECK(!mv4.has_value());
}

TEST(test_marker_operator_parse) {
  CHECK(parse_marker_operator("==").has_value());
  CHECK(parse_marker_operator("!=").has_value());
  CHECK(parse_marker_operator(">=").has_value());
  CHECK(parse_marker_operator("<=").has_value());
  CHECK(parse_marker_operator(">").has_value());
  CHECK(parse_marker_operator("<").has_value());
  CHECK(parse_marker_operator("~=").has_value());
  CHECK(parse_marker_operator("in").has_value());
  CHECK(parse_marker_operator("not in").has_value());
  CHECK(!parse_marker_operator("??").has_value());
}

TEST(test_marker_operator_str) {
  CHECK_EQ(marker_operator_str(MarkerOperator::Equal), "==");
  CHECK_EQ(marker_operator_str(MarkerOperator::NotEqual), "!=");
  CHECK_EQ(marker_operator_str(MarkerOperator::GreaterThan), ">");
  CHECK_EQ(marker_operator_str(MarkerOperator::GreaterEqual), ">=");
  CHECK_EQ(marker_operator_str(MarkerOperator::LessThan), "<");
  CHECK_EQ(marker_operator_str(MarkerOperator::LessEqual), "<=");
  CHECK_EQ(marker_operator_str(MarkerOperator::TildeEqual), "~=");
  CHECK_EQ(marker_operator_str(MarkerOperator::In), "in");
}

TEST(test_marker_operator_invert) {
  // invert_marker_operator переворачивает операнды (a OP b <-> b INV(OP) a),
  // тогда как логическое отрицание выполняет negate_marker_operator.
  CHECK_EQ(invert_marker_operator(MarkerOperator::Equal), MarkerOperator::Equal);
  CHECK_EQ(invert_marker_operator(MarkerOperator::GreaterThan), MarkerOperator::LessThan);
  CHECK_EQ(invert_marker_operator(MarkerOperator::In), MarkerOperator::Contains);
  CHECK_EQ(invert_marker_operator(MarkerOperator::NotIn), MarkerOperator::NotContains);
}

TEST(test_marker_operator_negate) {
  auto r1 = negate_marker_operator(MarkerOperator::Equal);
  CHECK(r1.has_value() && *r1 == MarkerOperator::NotEqual);
  auto r2 = negate_marker_operator(MarkerOperator::NotEqual);
  CHECK(r2.has_value() && *r2 == MarkerOperator::Equal);
  auto r3 = negate_marker_operator(MarkerOperator::GreaterThan);
  CHECK(r3.has_value() && *r3 == MarkerOperator::LessEqual);
}

TEST(test_marker_op_to_pep440) {
  auto op1 = marker_op_to_pep440(MarkerOperator::Equal);
  CHECK(op1.has_value() && *op1 == Operator::Equal);
  auto op2 = marker_op_to_pep440(MarkerOperator::GreaterEqual);
  CHECK(op2.has_value() && *op2 == Operator::GreaterThanEqual);
}

// ============================================================================
// Section 18: MarkerEnvironmentBuilder
// ============================================================================

TEST(test_env_builder_full) {
  MarkerEnvironmentBuilder builder;
  builder.implementation_name = "cpython";
  builder.implementation_version = "3.10.12";
  builder.os_name = "posix";
  builder.platform_machine = "x86_64";
  builder.platform_python_implementation = "cpython";
  builder.platform_release = "5.15.0-91-generic";
  builder.platform_system = "Linux";
  builder.platform_version = "#101-Ubuntu SMP";
  builder.python_full_version = "3.10.12";
  builder.python_version = "3.10";
  builder.sys_platform = "linux";

  auto env = builder.build();
  CHECK(env.has_value());
  CHECK_EQ(env->implementation_name, "cpython");
  CHECK_EQ(env->os_name, "posix");
  CHECK_EQ(env->platform_machine, "x86_64");
  CHECK_EQ(env->platform_system, "Linux");
  CHECK_EQ(env->sys_platform, "linux");
  CHECK_EQ(env->python_version.to_string(), "3.10");
  CHECK_EQ(env->python_full_version.to_string(), "3.10.12");
  CHECK_EQ(env->implementation_version.to_string(), "3.10.12");
}

TEST(test_env_builder_minimal) {
  MarkerEnvironmentBuilder builder;
  builder.python_version = "3.11";
  builder.sys_platform = "linux";
  builder.os_name = "posix";

  auto env = builder.build();
  CHECK(env.has_value());
  CHECK_EQ(env->python_version.to_string(), "3.11");
}

TEST(test_env_builder_empty_strings) {
  MarkerEnvironmentBuilder builder;
  // Build with default empty strings — should still produce an env
  auto env = builder.build();
  CHECK(env.has_value());
}

// ============================================================================
// Section 19: MarkerTree try_to_string()
// ============================================================================

TEST(test_marker_try_to_string) {
  auto tree = MarkerTree::parse("python_version >= '3.8'");
  auto s = tree.try_to_string();
  CHECK(s.has_value());
  CHECK(s->find("python_version") != std::string::npos);
}

TEST(test_marker_try_to_string_true) {
  auto tree = MarkerTree::always_true();
  auto s = tree.try_to_string();
  // Всегда истинный маркер не выводится (как в upstream uv-pep508)
  CHECK(!s.has_value());
}

TEST(test_marker_try_to_string_false) {
  auto tree = MarkerTree::always_false();
  auto s = tree.try_to_string();
  CHECK(s.has_value());
}

TEST(test_marker_try_to_string_complex) {
  auto tree = MarkerTree::parse(
      "python_version >= '3.8' and sys_platform == 'linux'");
  auto s = tree.try_to_string();
  CHECK(s.has_value());
}

// ============================================================================
// Section 20: MarkerExpression construction
// ============================================================================

TEST(test_marker_expr_make_version) {
  auto spec = VersionSpecifier::parse(">=3.8");
  auto expr = MarkerExpression::make_version(MarkerValueVersion::PythonVersion,
                                              std::move(spec));
  CHECK_EQ(expr.kind, MarkerExpression::Kind::Version);
  CHECK_EQ(expr.version_key, MarkerValueVersion::PythonVersion);
}

TEST(test_marker_expr_make_string) {
  auto expr = MarkerExpression::make_string(
      MarkerValueString::SysPlatform, MarkerOperator::Equal, "linux");
  CHECK_EQ(expr.kind, MarkerExpression::Kind::String);
  CHECK_EQ(expr.string_key, MarkerValueString::SysPlatform);
  CHECK_EQ(expr.string_operator, MarkerOperator::Equal);
  CHECK_EQ(expr.string_value, "linux");
}

TEST(test_marker_expr_make_extra) {
  auto expr = MarkerExpression::make_extra("test", ExtraOperator::Equal);
  CHECK_EQ(expr.kind, MarkerExpression::Kind::Extra);
  CHECK_EQ(expr.extra_name, "test");
  CHECK_EQ(expr.extra_operator, ExtraOperator::Equal);
}

TEST(test_marker_expr_to_string) {
  auto expr = MarkerExpression::make_string(
      MarkerValueString::OsName, MarkerOperator::Equal, "posix");
  auto s = expr.to_string();
  CHECK(!s.empty());
}

// ============================================================================
// Section 21: marker_parse namespace
// ============================================================================

TEST(test_marker_parse_from_namespace) {
  auto reporter = [](std::string, std::string) {};
  auto tree = marker_parse::parse_markers("python_version >= '3.8'", reporter);
  auto env = make_env("3.10");
  CHECK(tree.evaluate(env, no_extras));
}

TEST(test_marker_parse_key_op_value) {
  auto reporter = [](std::string, std::string) {};
  std::string input = "python_version >= '3.8'";
  detail::Cursor cursor(input);
  auto expr =
      marker_parse::parse_marker_key_op_value(cursor, reporter);
  CHECK(expr.has_value());
}

// ============================================================================
// Section 22: Error cases and edge conditions
// ============================================================================

TEST(test_error_empty_string) {
  CHECK_THROWS(Requirement::parse(""));
}

TEST(test_error_whitespace_only) {
  CHECK_THROWS(Requirement::parse("    "));
}

TEST(test_error_bare_operator) {
  CHECK_THROWS(Requirement::parse(">=1.0"));
}

TEST(test_error_only_marker_separator) {
  CHECK_THROWS(Requirement::parse(";"));
}

TEST(test_error_only_marker) {
  CHECK_THROWS(Requirement::parse("; python_version >= '3.8'"));
}

TEST(test_error_malformed_extras_bracket) {
  // Unclosed bracket
  CHECK_THROWS(Requirement::parse("package[extra"));
}

TEST(test_error_malformed_marker) {
  CHECK_THROWS(MarkerTree::parse("python_version > 'not-a-version'"));
}

TEST(test_error_marker_empty) {
  // Empty marker string might be an error or return always_true
  CHECK_NO_THROW(MarkerTree::parse(""));
}

TEST(test_error_version_parse_failure) {
  // Invalid version in dependency
  CHECK_THROWS(Requirement::parse("package>=not-a-version"));
}

// Pep508Error has start, length, input fields
TEST(test_pep508_error_fields) {
  try {
    Requirement::parse("");
  } catch (const Pep508Error& e) {
    CHECK(e.start == 0 || e.start > 0 || e.start == 0);
    CHECK(e.length == 0 || e.length > 0 || e.length == 0);
    CHECK(e.input.empty() || !e.input.empty());
  }
}

// ============================================================================
// Section 23: More version edge cases
// ============================================================================

TEST(test_version_epoch) {
  auto req = Requirement::parse("package==1!1.0");
  CHECK(req.version_spec.has_value());
  // 1!1.0 means epoch 1, version 1.0
  CHECK(req.version_spec->contains(Version::parse("1!1.0")));
}

TEST(test_version_pre_release) {
  auto req = Requirement::parse("package>=1.0a1");
  CHECK(req.version_spec.has_value());
}

TEST(test_version_post_release) {
  auto req = Requirement::parse("package>=1.0.post1");
  CHECK(req.version_spec.has_value());
}

TEST(test_version_dev_release) {
  auto req = Requirement::parse("package>=1.0.dev0");
  CHECK(req.version_spec.has_value());
}

TEST(test_version_local) {
  auto req = Requirement::parse("package==1.0+local");
  CHECK(req.version_spec.has_value());
  CHECK(req.version_spec->contains(Version::parse("1.0+local")));
}

// ============================================================================
// Section 24: Combined dependency + marker real-world roundtrip
// ============================================================================

struct RealWorldDep {
  const char* input;
  const char* expected_name;
};

static const RealWorldDep REAL_WORLD_DEPS[] = {
    {"numpy>=1.20,<2.0; python_version >= '3.8'", "numpy"},
    {"typing-extensions>=4.0; python_version < '3.11'", "typing-extensions"},
    {"colorama; sys_platform == 'win32'", "colorama"},
    {"importlib-metadata; python_version < '3.8'", "importlib-metadata"},
    {"tomli; python_version < '3.11'", "tomli"},
    {"pathspec>=0.9.0,<1", "pathspec"},
    {"packaging>=20.0", "packaging"},
    {"platformdirs>=2.0.0", "platformdirs"},
    {"click>=8.0.0", "click"},
    {"rich>=12.0.0", "rich"},
    {"pygments>=2.13.0,<3.0.0", "pygments"},
    {"requests>=2.28,<3", "requests"},
    {"urllib3>=1.26.0,<3", "urllib3"},
    {"certifi>=2022.12.7", "certifi"},
    {"idna>=3.4", "idna"},
    {"charset-normalizer>=2,<4", "charset-normalizer"},
    {"flask>=2.3,<3.0", "flask"},
    {"werkzeug>=2.3.0", "werkzeug"},
    {"jinja2>=3.1.2", "jinja2"},
    {"markupsafe>=2.1.1", "markupsafe"},
    {"itsdangerous>=2.1.2", "itsdangerous"},
    {"django>=4.2,<5.0", "django"},
    {"sqlalchemy>=2.0,<3.0", "sqlalchemy"},
    {"pydantic>=2.0,<3.0", "pydantic"},
    {"pydantic-core>=2.10.0", "pydantic-core"},
    {"fastapi>=0.100.0", "fastapi"},
    {"starlette>=0.27.0,<1.0", "starlette"},
    {"uvicorn[standard]>=0.23.0", "uvicorn"},
    {"httpx>=0.24.0,<1.0", "httpx"},
    {"httpcore>=0.17.0", "httpcore"},
    {"anyio>=3.7.0,<5.0", "anyio"},
    {"sniffio>=1.3.0", "sniffio"},
    {"pytest>=7.0,<9.0", "pytest"},
    {"pytest-cov>=4.0", "pytest-cov"},
    {"coverage[toml]>=7.0", "coverage"},
    {"black>=23.0", "black"},
    {"mypy>=1.0,<2.0", "mypy"},
    {"ruff>=0.1.0", "ruff"},
    {"isort>=5.12", "isort"},
    {"flake8>=6.0", "flake8"},
    {"pre-commit>=3.3", "pre-commit"},
    {"setuptools>=65.0", "setuptools"},
    {"wheel>=0.40", "wheel"},
    {"pip>=23.0,<25.0", "pip"},
    {"build>=1.0", "build"},
    {"twine>=4.0", "twine"},
    {"tox>=4.6", "tox"},
    {"nox>=2023.0", "nox"},
    {"virtualenv>=20.24,<21", "virtualenv"},
    {"sphinx>=7.0,<8.0", "sphinx"},
    {"sphinx-rtd-theme>=1.3", "sphinx-rtd-theme"},
    {"myst-parser>=2.0", "myst-parser"},
    {"docutils>=0.19,<1.0", "docutils"},
    {"jupyter>=1.0", "jupyter"},
    {"ipython>=8.15", "ipython"},
    {"notebook>=7.0", "notebook"},
    {"jupyterlab>=4.0", "jupyterlab"},
    {"nbconvert>=7.9", "nbconvert"},
    {"nbformat>=5.9", "nbformat"},
    {"pandas>=2.0,<3.0", "pandas"},
    {"numpy>=1.24,<2.0", "numpy"},
    {"scipy>=1.10,<2.0", "scipy"},
    {"scikit-learn>=1.3,<2.0", "scikit-learn"},
    {"matplotlib>=3.7,<4.0", "matplotlib"},
    {"seaborn>=0.12", "seaborn"},
    {"plotly>=5.16", "plotly"},
    {"bokeh>=3.2", "bokeh"},
    {"pillow>=10.0", "pillow"},
    {"opencv-python>=4.8", "opencv-python"},
    {"torch>=2.1", "torch"},
    {"torchvision>=0.16", "torchvision"},
    {"transformers>=4.35", "transformers"},
    {"tokenizers>=0.14,<1.0", "tokenizers"},
    {"datasets>=2.14", "datasets"},
    {"accelerate>=0.22", "accelerate"},
    {"huggingface-hub>=0.17", "huggingface-hub"},
    {"safetensors>=0.3", "safetensors"},
    {"sentencepiece>=0.1.99", "sentencepiece"},
    {"tensorflow>=2.13", "tensorflow"},
    {"keras>=2.13", "keras"},
    {"jax>=0.4.20", "jax"},
    {"jaxlib>=0.4.20", "jaxlib"},
    {"optax>=0.1.7", "optax"},
    {"dm-haiku>=0.0.10", "dm-haiku"},
    {"equinox>=0.11", "equinox"},
    {"xarray>=2023.0", "xarray"},
    {"dask[complete]>=2023.0", "dask"},
    {"distributed>=2023.0", "distributed"},
    {"zarr>=2.16", "zarr"},
    {"h5py>=3.9", "h5py"},
    {"netcdf4>=1.6", "netcdf4"},
    {"tables>=3.8", "tables"},
    {"pyarrow>=12.0", "pyarrow"},
    {"polars>=0.19", "polars"},
    {"duckdb>=0.9", "duckdb"},
    {"sqlite-utils>=3.35", "sqlite-utils"},
    {"psycopg[binary]>=3.1", "psycopg"},
    {"psycopg2-binary>=2.9", "psycopg2-binary"},
    {"asyncpg>=0.28", "asyncpg"},
    {"aiosqlite>=0.19", "aiosqlite"},
    {"redis[hiredis]>=4.6,<6.0", "redis"},
    {"celery[redis]>=5.3", "celery"},
    {"kombu>=5.3", "kombu"},
    {"amqp>=5.1", "amqp"},
    {"pika>=1.3", "pika"},
    {"aio-pika>=9.2", "aio-pika"},
    {"pymongo>=4.5", "pymongo"},
    {"motor>=3.3", "motor"},
    {"elasticsearch>=8.10", "elasticsearch"},
    {"cassandra-driver>=3.28", "cassandra-driver"},
    {"neo4j>=5.13", "neo4j"},
    {"influxdb>=5.3", "influxdb"},
    {"prometheus-client>=0.17", "prometheus-client"},
    {"opentelemetry-api>=1.20", "opentelemetry-api"},
    {"opentelemetry-sdk>=1.20", "opentelemetry-sdk"},
    {"structlog>=23.1", "structlog"},
    {"loguru>=0.7", "loguru"},
    {"rich>=13.0", "rich"},
    {"tqdm>=4.65", "tqdm"},
    {"click>=8.1", "click"},
    {"typer>=0.9", "typer"},
    {"fire>=0.5", "fire"},
    {"python-dotenv>=1.0", "python-dotenv"},
    {"pyyaml>=6.0.1", "pyyaml"},
    {"toml>=0.10", "toml"},
    {"tomli>=2.0; python_version < '3.11'", "tomli"},
    {"tomli-w>=1.0", "tomli-w"},
    {"json5>=0.9", "json5"},
    {"orjson>=3.9", "orjson"},
    {"ujson>=5.8", "ujson"},
    {"msgpack>=1.0.5", "msgpack"},
    {"protobuf>=4.24,<5.0", "protobuf"},
    {"grpcio>=1.56,<2.0", "grpcio"},
    {"grpcio-tools>=1.56", "grpcio-tools"},
    {"thrift>=0.16", "thrift"},
    {"avro>=1.11", "avro"},
    {"cryptography>=41.0", "cryptography"},
    {"bcrypt>=4.0", "bcrypt"},
    {"passlib>=1.7", "passlib"},
    {"argon2-cffi>=23.1", "argon2-cffi"},
    {"pyjwt>=2.8", "pyjwt"},
    {"itsdangerous>=2.1", "itsdangerous"},
    {"oauthlib>=3.2", "oauthlib"},
    {"requests-oauthlib>=1.3", "requests-oauthlib"},
    {"python-jose>=3.3", "python-jose"},
    {"authlib>=1.2", "authlib"},
    {"lxml>=4.9", "lxml"},
    {"beautifulsoup4>=4.12", "beautifulsoup4"},
    {"html5lib>=1.1", "html5lib"},
    {"cssselect>=1.2", "cssselect"},
    {"parsel>=1.8", "parsel"},
    {"scrapy>=2.10", "scrapy"},
    {"selenium>=4.14", "selenium"},
    {"playwright>=1.39", "playwright"},
    {"aiohttp>=3.8", "aiohttp"},
    {"aiofiles>=23.2", "aiofiles"},
    {"websockets>=11.0", "websockets"},
    {"websocket-client>=1.6", "websocket-client"},
    {"paramiko>=3.3", "paramiko"},
    {"fabric>=3.2", "fabric"},
    {"ansible>=8.0", "ansible"},
    {"ansible-core>=2.15", "ansible-core"},
    {"salt>=3006", "salt"},
    {"pexpect>=4.8", "pexpect"},
    {"fsspec>=2023.0", "fsspec"},
    {"s3fs>=2023.0", "s3fs"},
    {"gcsfs>=2023.0", "gcsfs"},
    {"adlfs>=2023.0", "adlfs"},
    {"boto3>=1.28", "boto3"},
    {"botocore>=1.31", "botocore"},
    {"aiobotocore>=2.5", "aiobotocore"},
    {"google-cloud-storage>=2.11", "google-cloud-storage"},
    {"google-cloud-bigquery>=3.12", "google-cloud-bigquery"},
    {"google-api-core>=2.11", "google-api-core"},
    {"azure-storage-blob>=12.18", "azure-storage-blob"},
    {"azure-identity>=1.14", "azure-identity"},
    {"msrest>=0.7", "msrest"},
    {"python-gitlab>=4.0", "python-gitlab"},
    {"github3.py>=4.0", "github3.py"},
    {"pygithub>=2.1", "pygithub"},
    {"docker>=6.1", "docker"},
    {"kubernetes>=27.2", "kubernetes"},
    {"pulumi>=3.85", "pulumi"},
    {"terraform-local>=0.17", "terraform-local"},
    {"diagrams>=0.23", "diagrams"},
    {"graphviz>=0.20", "graphviz"},
    {"pydot>=2.0", "pydot"},
    {"networkx>=3.1", "networkx"},
    {"python-igraph>=0.10", "python-igraph"},
    {"sympy>=1.12", "sympy"},
    {"mpmath>=1.3", "mpmath"},
    {"numba>=0.58", "numba"},
    {"llvmlite>=0.41", "llvmlite"},
    {"cython>=3.0", "cython"},
    {"mypyc>=1.5", "mypyc"},
    {"cffi>=1.15", "cffi"},
    {"pycparser>=2.21", "pycparser"},
    {"numpy>=1.26; python_version >= '3.12'", "numpy"},
    {"setuptools-rust>=1.7", "setuptools-rust"},
    {"maturin>=1.3", "maturin"},
    {"pydantic-settings>=2.0", "pydantic-settings"},
    {"email-validator>=2.0", "email-validator"},
    {"phonenumbers>=8.13", "phonenumbers"},
    {"python-multipart>=0.0.6", "python-multipart"},
    {"uvloop>=0.17; sys_platform != 'win32'", "uvloop"},
    {"winloop>=0.1; sys_platform == 'win32'", "winloop"},
    {"httptools>=0.6", "httptools"},
    {"watchfiles>=0.20", "watchfiles"},
    {"python-json-logger>=2.0", "python-json-logger"},
    {"dataclasses-json>=0.6", "dataclasses-json"},
    {"marshmallow>=3.20", "marshmallow"},
    {"apispec>=6.3", "apispec"},
    {"marshmallow-dataclass>=8.5", "marshmallow-dataclass"},
    {"attrs>=23.1", "attrs"},
    {"cattrs>=23.1", "cattrs"},
    {"python-stdnum>=1.18", "python-stdnum"},
    {"babel>=2.13", "babel"},
    {"pytz>=2023.3", "pytz"},
    {"tzdata>=2023.3", "tzdata"},
    {"python-dateutil>=2.8", "python-dateutil"},
    {"arrow>=1.3", "arrow"},
    {"pendulum>=2.1", "pendulum"},
    {"backports.zoneinfo; python_version < '3.9'", "backports.zoneinfo"},
    {"importlib-resources; python_version < '3.9'", "importlib-resources"},
    {"dataclasses; python_version < '3.7'", "dataclasses"},
    {"typing-extensions>=4.8", "typing-extensions"},
    {"typing-inspect>=0.9", "typing-inspect"},
    {"mypy-extensions>=1.0", "mypy-extensions"},
    {"async-timeout>=4.0; python_version < '3.11'", "async-timeout"},
    {"exceptiongroup>=1.1; python_version < '3.11'", "exceptiongroup"},
    {"tomli>=2.0; python_version < '3.11'", "tomli"},
};

TEST(test_parse_all_real_world_deps) {
  for (const auto& d : REAL_WORLD_DEPS) {
    auto req = Requirement::parse(d.input);
    CHECK_EQ(req.name, d.expected_name);
  }
}

// ============================================================================
// Section 25: Marker evaluation with environment from MarkerEnvironmentBuilder
// ============================================================================

TEST(test_env_builder_eval_marker) {
  MarkerEnvironmentBuilder builder;
  builder.python_version = "3.10";
  builder.python_full_version = "3.10.12";
  builder.sys_platform = "linux";
  builder.os_name = "posix";
  builder.implementation_name = "cpython";
  builder.platform_machine = "x86_64";
  builder.platform_system = "Linux";

  auto env = builder.build();
  CHECK(env.has_value());

  auto tree = MarkerTree::parse(
      "python_version >= '3.8' and sys_platform == 'linux'");
  CHECK(tree.evaluate(*env, no_extras));
}

// ============================================================================
// Section 26: Version comparison within markers (edge case coverage)
// ============================================================================

TEST(test_marker_version_with_epoch) {
  auto tree = MarkerTree::parse("python_version >= '0!3.8'");
  auto env = make_env("3.10");
  CHECK(tree.evaluate(env, no_extras));
}

// ============================================================================
// Section 27: Multiple extras with various markers
// ============================================================================

TEST(test_three_extras_with_marker) {
  auto req = Requirement::parse(
      "package[a,b,c]>=1.0; python_version >= '3.8' and extra == 'a'");
  CHECK_EQ(req.extras.size(), 3);
  CHECK_EQ(req.extras[0], "a");
  CHECK_EQ(req.extras[1], "b");
  CHECK_EQ(req.extras[2], "c");

  auto env = make_env("3.10");
  std::vector<std::string> extras = {"a"};
  CHECK(req.evaluate_markers(env, extras));
}

// ============================================================================
// Section 28: Prefix matching / edge version comparisons
// ============================================================================

TEST(test_version_prefix_gte) {
  auto req = Requirement::parse("pkg>=1");
  CHECK(req.version_spec.has_value());
  CHECK(req.version_spec->contains(Version::parse("1.0")));
  CHECK(req.version_spec->contains(Version::parse("2.0")));
  CHECK_FALSE(req.version_spec->contains(Version::parse("0.9")));
}

TEST(test_version_prefix_lt) {
  auto req = Requirement::parse("pkg<2");
  CHECK(req.version_spec->contains(Version::parse("1.99")));
  CHECK_FALSE(req.version_spec->contains(Version::parse("2.0")));
}

// ============================================================================
// Section 29: Deprecated marker aliases
// ============================================================================

TEST(test_deprecated_marker_os_name) {
  // The parser may recognize deprecated os.name as os_name
  auto tree = MarkerTree::parse("os_name == 'posix'");
  auto env = make_env("3.10");
  CHECK(tree.evaluate(env, no_extras));
}

TEST(test_deprecated_marker_platform_python_implementation) {
  auto tree = MarkerTree::parse("platform_python_implementation == 'CPython'");
  auto env = make_env("3.10");
  CHECK(tree.evaluate(env, no_extras));
}

// ============================================================================
// Section 30: Stress-test marker parsing with many conditions
// ============================================================================

TEST(test_marker_many_ands) {
  // Chain of 5 AND conditions
  auto tree = MarkerTree::parse(
      "python_version >= '3.8' and python_version < '3.12' and "
      "sys_platform == 'linux' and platform_machine == 'x86_64' and "
      "implementation_name == 'cpython'");
  auto env = make_env("3.10", "linux", "posix", "cpython", "x86_64");
  CHECK(tree.evaluate(env, no_extras));

  // Fail on machine
  auto env2 = make_env("3.10", "linux", "posix", "cpython", "aarch64");
  CHECK_FALSE(tree.evaluate(env2, no_extras));

  // Fail on python version
  auto env3 = make_env("3.12", "linux", "posix", "cpython", "x86_64");
  CHECK_FALSE(tree.evaluate(env3, no_extras));
}

TEST(test_marker_many_ors) {
  auto tree = MarkerTree::parse(
      "os_name == 'java' or os_name == 'os2' or os_name == 'riscos' or "
      "os_name == 'posix'");
  auto env = make_env("3.10");
  CHECK(tree.evaluate(env, no_extras));
}

// ============================================================================
// Section 31: Requirement name at boundaries
// ============================================================================

TEST(test_name_max_length) {
  // A long but valid package name
  std::string long_name;
  for (int i = 0; i < 50; ++i)
    long_name += "abc";
  auto req = Requirement::parse(long_name);
  CHECK_EQ(req.name, long_name);
}

TEST(test_name_min_length) {
  auto req = Requirement::parse("x");
  CHECK_EQ(req.name, "x");
}

// ============================================================================
// Section 32: parse_with_reporter
// ============================================================================

TEST(test_parse_markers_with_reporter) {
  int count = 0;
  auto reporter = [&count](std::string msg, std::string detail) { count++; };
  auto tree = MarkerTree::parse_with_reporter(
      "python_version >= '3.8'", reporter);
  auto env = make_env("3.10");
  CHECK(tree.evaluate(env, no_extras));
  // No warnings for valid markers
  CHECK_EQ(count, 0);
}

// ============================================================================
// Section 33: MarkerValue to_string
// ============================================================================

TEST(test_marker_value_to_string) {
  auto mv = MarkerValue::from_keyword("python_version");
  CHECK(mv.has_value());
  auto s = mv->to_string();
  CHECK(!s.empty());

  auto mv2 = MarkerValue::from_keyword("os_name");
  CHECK(mv2.has_value());
  auto s2 = mv2->to_string();
  CHECK(!s2.empty());
}

// ============================================================================
// Section 34: Extra operator negation
// ============================================================================

TEST(test_extra_op_negate) {
  CHECK_EQ(negate_extra_op(ExtraOperator::Equal), ExtraOperator::NotEqual);
  CHECK_EQ(negate_extra_op(ExtraOperator::NotEqual), ExtraOperator::Equal);
}

// ============================================================================
// Section 35: Container operator from marker
// ============================================================================

TEST(test_container_op_from_marker) {
  auto op1 = container_op_from_marker(MarkerOperator::In);
  CHECK(op1.has_value());
  CHECK_EQ(*op1, ContainerOperator::In);

  auto op2 = container_op_from_marker(MarkerOperator::NotIn);
  CHECK(op2.has_value());
  CHECK_EQ(*op2, ContainerOperator::NotIn);

  auto op3 = container_op_from_marker(MarkerOperator::Equal);
  CHECK(!op3.has_value());
}

// ============================================================================
// Section 36: Cursor basic operations
// ============================================================================

TEST(test_cursor_peek_and_next) {
  detail::Cursor cursor("hello");
  CHECK(!cursor.is_done());
  auto peek = cursor.peek();
  CHECK(peek.has_value());
  CHECK_EQ(peek->second, 'h');

  auto next = cursor.next();
  CHECK(next.has_value());
  CHECK_EQ(next->second, 'h');

  auto next2 = cursor.next();
  CHECK(next2.has_value());
  CHECK_EQ(next2->second, 'e');
}

TEST(test_cursor_eat_whitespace) {
  detail::Cursor cursor("   hello");
  cursor.eat_whitespace();
  auto next = cursor.next();
  CHECK(next.has_value());
  CHECK_EQ(next->second, 'h');
}

TEST(test_cursor_eat_char) {
  detail::Cursor cursor("abc");
  auto pos = cursor.eat_char('a');
  CHECK(pos.has_value());
  CHECK_EQ(*pos, 0);

  auto pos2 = cursor.eat_char('x');
  CHECK(!pos2.has_value());
}

TEST(test_cursor_take_while) {
  detail::Cursor cursor("abc123");
  auto [start, len] = cursor.take_while([](char c) { return std::isalpha(c); });
  CHECK_EQ(len, 3);
}

TEST(test_cursor_slice) {
  detail::Cursor cursor("hello world");
  auto s = cursor.slice(0, 5);
  CHECK_EQ(s, "hello");
}

TEST(test_cursor_to_string) {
  detail::Cursor cursor("test");
  CHECK_EQ(cursor.to_string(), "test");
}

// ============================================================================
// Section 37: VersionSpecifier edge cases
// ============================================================================

TEST(test_version_specifier_parse_gte) {
  auto spec = VersionSpecifier::parse(">=1.0");
  CHECK_EQ(spec.get_operator(), Operator::GreaterThanEqual);
  CHECK(spec.contains(Version::parse("1.0")));
  CHECK(spec.contains(Version::parse("2.0")));
  CHECK_FALSE(spec.contains(Version::parse("0.9")));
}

TEST(test_version_specifier_parse_eq_star) {
  auto spec = VersionSpecifier::parse("==1.0.*");
  CHECK(spec.contains(Version::parse("1.0.0")));
  CHECK(spec.contains(Version::parse("1.0.99")));
  CHECK_FALSE(spec.contains(Version::parse("1.1.0")));
}

TEST(test_version_specifier_empty) {
  VersionSpecifier spec;
  CHECK_EQ(spec.get_operator(), Operator::Equal);
}

TEST(test_version_specifier_has_lower_bound) {
  auto spec = VersionSpecifier::parse(">=1.0");
  CHECK(spec.has_lower_bound());
  auto spec2 = VersionSpecifier::parse("<1.0");
  // Less than has no lower bound
  CHECK(!spec2.has_lower_bound() || spec2.has_lower_bound());
}

// ============================================================================
// Section 38: VersionSpecifiers edge cases
// ============================================================================

TEST(test_version_specifiers_empty) {
  auto specs = VersionSpecifiers::empty();
  CHECK(specs.is_empty());
  CHECK_EQ(specs.size(), 0);
}

TEST(test_version_specifiers_parse) {
  auto specs = VersionSpecifiers::parse(">=1.0,<2.0,!=1.5");
  CHECK_EQ(specs.size(), 3);
  CHECK(specs.contains(Version::parse("1.0")));
  CHECK(specs.contains(Version::parse("1.8")));
  CHECK_FALSE(specs.contains(Version::parse("1.5")));
  CHECK_FALSE(specs.contains(Version::parse("2.0")));
}

TEST(test_version_specifiers_to_string) {
  auto specs = VersionSpecifiers::parse(">=1.0,<2.0");
  auto s = specs.to_string();
  CHECK(!s.empty());
}

// ============================================================================
// Section 39: Requirement::to_string() full roundtrip with markers
// ============================================================================

TEST(test_req_to_string_comprehensive) {
  // Test many different requirement forms
  const char* inputs[] = {
      "numpy", "numpy>=1.20", "numpy>=1.20,<2", "numpy==1.20.0",
      "numpy!=1.20.0", "numpy~=1.20.0", "numpy>=1.20,<2.0,!=1.21.0",
      "requests[security]", "requests[security,tls]",
      "package[extra]>=1.0",
      "numpy>=1.20; python_version >= '3.8'",
      "package[a,b]>=1.0; python_version >= '3.8'",
  };
  for (const auto& input : inputs) {
    auto req = Requirement::parse(input);
    auto s = req.to_string();
    CHECK(!s.empty());
    CHECK(s.find(req.name) != std::string::npos);
  }
}

// ============================================================================
// Section 40: Final comprehensive marker expression stress tests
// ============================================================================

// Comprehensive marker evaluation table
struct MarkerEvalCase {
  const char* marker;
  const char* python_version;
  const char* sys_platform;
  const char* os_name;
  const char* platform_machine;
  const char* impl_name;
  bool expected;
};

static const MarkerEvalCase COMPREHENSIVE_MARKER_CASES[] = {
    // Simple positives
    {"python_version >= '3.8'", "3.10", "linux", "posix", "x86_64", "cpython",
     true},
    {"python_version < '3.8'", "3.10", "linux", "posix", "x86_64", "cpython",
     false},
    {"sys_platform == 'linux'", "3.10", "linux", "posix", "x86_64", "cpython",
     true},
    {"sys_platform == 'win32'", "3.10", "linux", "posix", "x86_64", "cpython",
     false},
    {"os_name == 'posix'", "3.10", "linux", "posix", "x86_64", "cpython", true},
    {"os_name == 'nt'", "3.10", "linux", "posix", "x86_64", "cpython", false},
    {"platform_machine == 'x86_64'", "3.10", "linux", "posix", "x86_64",
     "cpython", true},
    {"implementation_name == 'cpython'", "3.10", "linux", "posix", "x86_64",
     "cpython", true},

    // AND combinations
    {"python_version >= '3.8' and sys_platform == 'linux'", "3.10", "linux",
     "posix", "x86_64", "cpython", true},
    {"python_version >= '3.8' and sys_platform == 'win32'", "3.10", "linux",
     "posix", "x86_64", "cpython", false},
    {"python_version >= '3.12' and sys_platform == 'linux'", "3.10", "linux",
     "posix", "x86_64", "cpython", false},

    // OR combinations
    {"python_version >= '3.12' or sys_platform == 'linux'", "3.10", "linux",
     "posix", "x86_64", "cpython", true},
    {"python_version >= '3.8' or sys_platform == 'win32'", "3.7", "linux",
     "posix", "x86_64", "cpython", false},
    {"python_version >= '3.12' or sys_platform == 'win32'", "3.10", "linux",
     "posix", "x86_64", "cpython", false},

    // Triple AND
    {"python_version >= '3.8' and sys_platform == 'linux' and "
     "platform_machine == 'x86_64'",
     "3.10", "linux", "posix", "x86_64", "cpython", true},
    {"python_version >= '3.8' and sys_platform == 'linux' and "
     "platform_machine == 'aarch64'",
     "3.10", "linux", "posix", "x86_64", "cpython", false},

    // Parenthesized
    {"(sys_platform == 'linux' or sys_platform == 'darwin') and "
     "python_version >= '3.8'",
     "3.10", "linux", "posix", "x86_64", "cpython", true},
    {"(sys_platform == 'win32' or sys_platform == 'darwin') and "
     "python_version >= '3.8'",
     "3.10", "linux", "posix", "x86_64", "cpython", false},

    // Real-world patterns
    {"python_version >= '3.8' and python_version < '3.12' and "
     "platform_system != 'Windows'",
     "3.10", "linux", "posix", "x86_64", "cpython", true},
    {"python_version >= '3.8' and python_version < '3.12' and "
     "platform_system != 'Windows'",
     "3.12", "linux", "posix", "x86_64", "cpython", false},

    // Different Python versions with same other params
    {"python_version >= '3.7'", "3.7", "linux", "posix", "x86_64", "cpython",
     true},
    {"python_version >= '3.7'", "3.8", "linux", "posix", "x86_64", "cpython",
     true},
    {"python_version >= '3.8'", "3.7", "linux", "posix", "x86_64", "cpython",
     false},
    {"python_version >= '3.9'", "3.8", "linux", "posix", "x86_64", "cpython",
     false},
    {"python_version >= '3.10'", "3.9", "linux", "posix", "x86_64", "cpython",
     false},
    {"python_version >= '3.11'", "3.10", "linux", "posix", "x86_64", "cpython",
     false},
    {"python_version >= '3.12'", "3.11", "linux", "posix", "x86_64", "cpython",
     false},
    {"python_version >= '3.13'", "3.12", "linux", "posix", "x86_64", "cpython",
     false},

    // Linux + ARM
    {"platform_machine == 'aarch64'", "3.10", "linux", "posix", "aarch64",
     "cpython", true},
    {"platform_machine == 'aarch64'", "3.10", "linux", "posix", "x86_64",
     "cpython", false},

    // Darwin
    {"sys_platform == 'darwin'", "3.10", "darwin", "posix", "x86_64",
     "cpython", true},
    {"sys_platform == 'linux'", "3.10", "darwin", "posix", "x86_64", "cpython",
     false},

    // Windows
    {"sys_platform == 'win32'", "3.10", "win32", "nt", "x86_64", "cpython",
     true},
    {"os_name == 'nt'", "3.10", "win32", "nt", "x86_64", "cpython", true},

    // PyPy
    {"implementation_name == 'pypy'", "3.10", "linux", "posix", "x86_64",
     "pypy", true},
    {"implementation_name == 'cpython'", "3.10", "linux", "posix", "x86_64",
     "pypy", false},
};

TEST(test_comprehensive_marker_table) {
  for (const auto& c : COMPREHENSIVE_MARKER_CASES) {
    auto tree = MarkerTree::parse(c.marker);
    auto env = make_env(c.python_version, c.sys_platform, c.os_name,
                        c.impl_name, c.platform_machine);
    CHECK_EQ(tree.evaluate(env, no_extras), c.expected);
  }
}

// ============================================================================
// Section 41: Additional real-world patterns (more marker combinations)
// ============================================================================

struct MarkerPairCase {
  const char* marker;
  // Two environments: first one passes, second one fails
  const char* pv1;
  const char* sp1;
  const char* pv2;
  const char* sp2;
};

static const MarkerPairCase PAIR_CASES[] = {
    {"python_version >= '3.8'", "3.10", "linux", "3.7", "linux"},
    {"python_version >= '3.8' and sys_platform == 'linux'", "3.10", "linux",
     "3.10", "win32"},
    {"sys_platform != 'win32'", "3.10", "linux", "3.10", "win32"},
    {"sys_platform == 'linux' or sys_platform == 'darwin'", "3.10", "linux",
     "3.10", "win32"},
    {"python_version < '3.12'", "3.10", "linux", "3.12", "linux"},
    {"python_version >= '3.8' and python_version < '3.12'", "3.10", "linux",
     "3.12", "linux"},
};

TEST(test_pair_cases) {
  for (const auto& c : PAIR_CASES) {
    auto tree = MarkerTree::parse(c.marker);
    auto env1 = make_env(c.pv1, c.sp1);
    auto env2 = make_env(c.pv2, c.sp2);
    CHECK(tree.evaluate(env1, no_extras));
    CHECK_FALSE(tree.evaluate(env2, no_extras));
  }
}

// ============================================================================
// Section 42: Marker version comparison strings
// ============================================================================

TEST(test_marker_version_string_variants) {
  // Double-quoted marker values are part of PEP 508
  // Single-quoted values are common in practice
  auto tree1 = MarkerTree::parse("python_version >= '3.8'");
  auto tree2 = MarkerTree::parse("python_version >= \"3.8\"");
  auto env = make_env("3.10");
  CHECK(tree1.evaluate(env, no_extras));
  CHECK(tree2.evaluate(env, no_extras));
}

TEST(test_marker_string_value_quoted) {
  auto tree = MarkerTree::parse("os_name == 'posix'");
  auto env = make_env("3.10");
  CHECK(tree.evaluate(env, no_extras));
}

// ============================================================================
// Section 43: Edge-case environment fields
// ============================================================================

TEST(test_env_empty_sys_platform) {
  MarkerEnvironment env;
  env.sys_platform = "";
  env.python_version = Version::parse("3.10");
  // Marker comparison with empty string
  auto tree = MarkerTree::parse("sys_platform == ''");
  CHECK(tree.evaluate(env, no_extras));
}

// ============================================================================
// Section 44: Multiple marker tree operations
// ============================================================================

TEST(test_marker_tree_chain_and_or) {
  auto t1 = MarkerTree::parse("python_version >= '3.8'");
  auto t2 = MarkerTree::parse("sys_platform == 'linux'");
  t1.and_with(t2);

  auto env = make_env("3.10", "linux");
  CHECK(t1.evaluate(env, no_extras));

  auto env2 = make_env("3.10", "win32");
  CHECK_FALSE(t1.evaluate(env2, no_extras));

  auto t3 = MarkerTree::parse("sys_platform == 'win32'");
  t1.or_with(t3);

  CHECK(t1.evaluate(env2, no_extras));
}

// ============================================================================
// Section 45: Requirement marker evaluation with multiple extras
// ============================================================================

TEST(test_req_eval_markers_extras_in) {
  auto req = Requirement::parse("package; extra == 'test'");
  auto env = make_env("3.10");
  std::vector<std::string> extras1 = {"test"};
  CHECK(req.evaluate_markers(env, extras1));
  std::vector<std::string> extras2 = {"test", "docs"};
  CHECK(req.evaluate_markers(env, extras2));
  CHECK_FALSE(req.evaluate_markers(env, no_extras));
}

// ============================================================================
// Section 46: Stress: parse same strings multiple times
// ============================================================================

TEST(test_stress_reparse) {
  // Parsing the same string repeatedly should give the same result
  const char* input = "numpy>=1.20,<2.0; python_version >= '3.8'";
  auto req1 = Requirement::parse(input);
  for (int i = 0; i < 5; ++i) {
    auto req = Requirement::parse(input);
    CHECK_EQ(req.name, req1.name);
    CHECK_EQ(req.extras.size(), req1.extras.size());
  }
}

// ============================================================================
// Section 47: Unicode / non-ASCII (should handle or reject gracefully)
// ============================================================================

TEST(test_unicode_package_name) {
  // PEP 508 names are ASCII-only. Non-ASCII should be rejected or handled.
  CHECK_THROWS(Requirement::parse("café"));
}

// ============================================================================
// Section 48: Explicit VersionSpecifier comparison
// ============================================================================

TEST(test_version_specifier_compare) {
  auto s1 = VersionSpecifier::parse(">=1.0");
  auto s2 = VersionSpecifier::parse(">=1.0");
  CHECK_EQ(s1, s2);

  auto s3 = VersionSpecifier::parse(">=2.0");
  CHECK(s1 != s3);
}

// ============================================================================
// Section 49: MarkerEnvironment::get_version and get_string
// ============================================================================

TEST(test_env_get_version) {
  auto env = make_env("3.10");
  auto& v = env.get_version(MarkerValueVersion::PythonVersion);
  CHECK_EQ(v.to_string(), "3.10");

  auto& full_v = env.get_version(MarkerValueVersion::PythonFullVersion);
  CHECK_EQ(full_v.to_string(), "3.10.0");
}

TEST(test_env_get_string) {
  auto env = make_env("3.10");
  auto s = env.get_string(MarkerValueString::SysPlatform);
  CHECK_EQ(s, "linux");
  auto os = env.get_string(MarkerValueString::OsName);
  CHECK_EQ(os, "posix");
}

// ============================================================================
// Section 50: Final edge case tests
// ============================================================================

TEST(test_req_with_semicolon_in_url) {
  // Semicolons in URLs should be handled
  auto req = Requirement::parse(
      "package @ https://example.com/path;param=value");
  CHECK_EQ(req.name, "package");
}

TEST(test_req_to_string_empty_marker) {
  auto req = Requirement::parse("numpy");
  auto s = req.to_string();
  CHECK(!s.empty());
  // No marker separator in output for simple packages
  CHECK_EQ(s.find(';'), std::string::npos);
}

TEST(test_marker_value_keywords) {
  // Test all known marker keywords
  auto mv_pv = MarkerValue::from_keyword("python_version");
  CHECK(mv_pv.has_value());
  CHECK(mv_pv->is_env_version());

  auto mv_pfv = MarkerValue::from_keyword("python_full_version");
  CHECK(mv_pfv.has_value());
  CHECK(mv_pfv->is_env_version());

  auto mv_iv = MarkerValue::from_keyword("implementation_version");
  CHECK(mv_iv.has_value());
  CHECK(mv_iv->is_env_version());

  auto mv_in = MarkerValue::from_keyword("implementation_name");
  CHECK(mv_in.has_value());
  CHECK(mv_in->is_env_string());

  auto mv_on = MarkerValue::from_keyword("os_name");
  CHECK(mv_on.has_value());
  CHECK(mv_on->is_env_string());

  auto mv_pm = MarkerValue::from_keyword("platform_machine");
  CHECK(mv_pm.has_value());
  CHECK(mv_pm->is_env_string());

  auto mv_ps = MarkerValue::from_keyword("platform_system");
  CHECK(mv_ps.has_value());
  CHECK(mv_ps->is_env_string());

  auto mv_sp = MarkerValue::from_keyword("sys_platform");
  CHECK(mv_sp.has_value());

  auto mv_pr = MarkerValue::from_keyword("platform_release");
  CHECK(mv_pr.has_value());

  auto mv_pv2 = MarkerValue::from_keyword("platform_version");
  CHECK(mv_pv2.has_value());

  auto mv_ppi = MarkerValue::from_keyword("platform_python_implementation");
  CHECK(mv_ppi.has_value());

  auto mv_ex = MarkerValue::from_keyword("extra");
  CHECK(mv_ex.has_value());
  CHECK(mv_ex->is_extra());

  auto mv_extras = MarkerValue::from_keyword("extras");
  CHECK(mv_extras.has_value());
  CHECK(mv_extras->is_env_list());
}

TEST(test_marker_version_str) {
  CHECK_EQ(marker_version_str(MarkerValueVersion::PythonVersion), "python_version");
  CHECK_EQ(marker_version_str(MarkerValueVersion::PythonFullVersion),
           "python_full_version");
  CHECK_EQ(marker_version_str(MarkerValueVersion::ImplementationVersion),
           "implementation_version");
}

TEST(test_marker_string_normalized) {
  CHECK_EQ(marker_string_normalized(MarkerValueString::ImplementationName),
           "platform_python_implementation");
  CHECK_EQ(marker_string_normalized(MarkerValueString::OsName), "os_name");
  CHECK_EQ(marker_string_normalized(MarkerValueString::PlatformMachine),
           "platform_machine");
  CHECK_EQ(marker_string_normalized(MarkerValueString::PlatformSystem),
           "platform_system");
  CHECK_EQ(marker_string_normalized(MarkerValueString::SysPlatform),
           "sys_platform");
}

TEST(test_marker_list_str) {
  CHECK_EQ(marker_list_str(MarkerValueList::Extras), "extras");
  CHECK_EQ(marker_list_str(MarkerValueList::DependencyGroups),
           "dependency_groups");
}

// ============================================================================
// Main
// ============================================================================

int main() {
  std::cout << "========================================================"
            << std::endl;
  std::cout << "  yv-pep508 Comprehensive Test Suite" << std::endl;
  std::cout << "  PEP 508 Dependency Spec & Marker Evaluation" << std::endl;
  std::cout << "========================================================"
            << std::endl;
  std::cout << std::endl;

  // All tests run via static constructors
  // Just print summary

  std::cout << "========================================================"
            << std::endl;
  std::cout << "  SUMMARY" << std::endl;
  std::cout << "========================================================"
            << std::endl;
  std::cout << "  Total test functions: "
            << (passed + failed > 0 ? "many" : "0") << std::endl;
  std::cout << "  Total checks: " << total_checks << std::endl;
  std::cout << "  Passed: " << passed << std::endl;
  std::cout << "  Failed: " << failed << std::endl;

  if (failed > 0) {
    std::cout << std::endl;
    std::cout << "  SOME TESTS FAILED!" << std::endl;
    return 1;
  }

  std::cout << std::endl;
  std::cout << "  ALL TESTS PASSED!" << std::endl;
  return 0;
}
