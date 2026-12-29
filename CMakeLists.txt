cmake_minimum_required(VERSION 3.20)
project(yv VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Global include directories
set(YV_INCLUDE_DIR ${CMAKE_SOURCE_DIR}/include)
set(YV_CRATES_DIR ${CMAKE_SOURCE_DIR}/crates)

include_directories(${YV_INCLUDE_DIR})

# ---- System Dependencies ----
find_package(Threads REQUIRED)
find_package(CURL REQUIRED)
find_package(OpenSSL REQUIRED)
find_package(ZLIB REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBARCHIVE IMPORTED_TARGET libarchive)
pkg_check_modules(LIBZSTD IMPORTED_TARGET libzstd)
pkg_check_modules(LIBLZMA IMPORTED_TARGET liblzma)
pkg_check_modules(LIBGIT2 IMPORTED_TARGET libgit2)
find_package(BZip2)

# ---- FetchContent Dependencies ----
include(FetchContent)
set(FETCHCONTENT_QUIET ON)
set(JSON_BuildTests OFF CACHE INTERNAL "")
set(CLI11_BUILD_TESTS OFF CACHE INTERNAL "")
set(CLI11_BUILD_EXAMPLES OFF CACHE INTERNAL "")
set(TOML11_BUILD_TESTS OFF CACHE INTERNAL "")
set(SPDLOG_BUILD_EXAMPLE OFF CACHE INTERNAL "")
set(HTTPLIB_TEST OFF CACHE INTERNAL "")

# nlohmann/json
FetchContent_Declare(nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG v3.11.3
)
FetchContent_MakeAvailable(nlohmann_json)

# CLI11 (replaces clap)
FetchContent_Declare(cli11
    GIT_REPOSITORY https://github.com/CLIUtils/CLI11.git
    GIT_TAG v2.4.2
)
FetchContent_MakeAvailable(cli11)

# spdlog (replaces tracing)
FetchContent_Declare(spdlog
    GIT_REPOSITORY https://github.com/gabime/spdlog.git
    GIT_TAG v1.15.2
)
FetchContent_MakeAvailable(spdlog)

# toml11 (replaces toml/toml_edit)
FetchContent_Declare(toml11
    GIT_REPOSITORY https://github.com/ToruNiina/toml11.git
    GIT_TAG v4.4.0
)
FetchContent_MakeAvailable(toml11)

# cpp-httplib (replaces reqwest/hyper for HTTP)
FetchContent_Declare(cpp_httplib
    GIT_REPOSITORY https://github.com/yhirose/cpp-httplib.git
    GIT_TAG v0.18.5
)
FetchContent_MakeAvailable(cpp_httplib)

# ---- YV Internal Libraries (in dependency order) ----

# Tier 0: Leaf crates with no internal dependencies
add_subdirectory(crates/yv-version)
add_subdirectory(crates/yv-flags)
add_subdirectory(crates/yv-small-str)
add_subdirectory(crates/yv-errors)
add_subdirectory(crates/yv-fastid)
add_subdirectory(crates/yv-once-map)
add_subdirectory(crates/yv-redacted)
add_subdirectory(crates/yv-warnings)
add_subdirectory(crates/yv-console)
add_subdirectory(crates/yv-logging)
add_subdirectory(crates/yv-options-metadata)
add_subdirectory(crates/yv-toml)
add_subdirectory(crates/yv-netrc)
# TODO: these crates not yet ported
# add_subdirectory(crates/yv-macros)
# add_subdirectory(crates/yv-performance-memory-allocator)
# add_subdirectory(crates/yv-keyring)
# add_subdirectory(crates/yv-windows-util)
# add_subdirectory(crates/yv-unix-util)

# Tier 1: Foundational crates
add_subdirectory(crates/yv-static)
add_subdirectory(crates/yv-fs)
add_subdirectory(crates/yv-cache-key)
add_subdirectory(crates/yv-cache-info)
add_subdirectory(crates/yv-cache)
add_subdirectory(crates/yv-configuration)
add_subdirectory(crates/yv-auth)

# Algorithmic crates
add_subdirectory(crates/yv-pep440)
add_subdirectory(crates/yv-pep508)
add_subdirectory(crates/yv-resolver)

# Distribution crates
add_subdirectory(crates/yv-distribution-types)
add_subdirectory(crates/yv-distribution)
add_subdirectory(crates/yv-install-wheel)

# Project management
add_subdirectory(crates/yv-workspace)
add_subdirectory(crates/yv-python)

# Networking
add_subdirectory(crates/yv-client)

# Additional types
add_subdirectory(crates/yv-normalize)
add_subdirectory(crates/yv-platform-tags)
add_subdirectory(crates/yv-pypi-types)
add_subdirectory(crates/yv-settings)
add_subdirectory(crates/yv-requirements)

# Installation
add_subdirectory(crates/yv-installer)
add_subdirectory(crates/yv-scripts)
add_subdirectory(crates/yv-dispatch)

# Utilities
add_subdirectory(crates/yv-extract)
add_subdirectory(crates/yv-bin-install)
add_subdirectory(crates/yv-globfilter)
add_subdirectory(crates/yv-build)

# More utilities
add_subdirectory(crates/yv-virtualenv)
add_subdirectory(crates/yv-state)
add_subdirectory(crates/yv-preview)
add_subdirectory(crates/yv-dirs)
add_subdirectory(crates/yv-shell)
add_subdirectory(crates/yv-metadata)

# Git and tools
add_subdirectory(crates/yv-git-types)
add_subdirectory(crates/yv-git)
add_subdirectory(crates/yv-types)
add_subdirectory(crates/yv-tool)
add_subdirectory(crates/yv-publish-tool)
add_subdirectory(crates/yv-test)
add_subdirectory(crates/yv-audit)
add_subdirectory(crates/yv-torch)
add_subdirectory(crates/yv-trampoline)
add_subdirectory(crates/yv-trampoline-builder)

# ---- Main YV Executable ----
add_subdirectory(crates/yv)

# ---- Tests ----
enable_testing()
add_subdirectory(tests)
