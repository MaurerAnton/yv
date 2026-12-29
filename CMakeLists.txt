cmake_minimum_required(VERSION 3.20)
project(yv VERSION 0.14.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Глобальные каталоги заголовков
set(YV_INCLUDE_DIR ${CMAKE_SOURCE_DIR}/include)
set(YV_CRATES_DIR ${CMAKE_SOURCE_DIR}/crates)

include_directories(${YV_INCLUDE_DIR})

# ---- Системные зависимости ----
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

# ---- Внешние зависимости через FetchContent ----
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

# CLI11 (замена clap)
FetchContent_Declare(cli11
    GIT_REPOSITORY https://github.com/CLIUtils/CLI11.git
    GIT_TAG v2.4.2
)
FetchContent_MakeAvailable(cli11)

# spdlog (замена tracing)
FetchContent_Declare(spdlog
    GIT_REPOSITORY https://github.com/gabime/spdlog.git
    GIT_TAG v1.15.2
)
FetchContent_MakeAvailable(spdlog)

# toml11 (замена toml / toml_edit)
FetchContent_Declare(toml11
    GIT_REPOSITORY https://github.com/ToruNiina/toml11.git
    GIT_TAG v4.4.0
)
FetchContent_MakeAvailable(toml11)

# cpp-httplib (встроенный HTTP-сервер для mock-тестов и вспомогательных запросов)
FetchContent_Declare(cpp_httplib
    GIT_REPOSITORY https://github.com/yhirose/cpp-httplib.git
    GIT_TAG v0.18.5
)
FetchContent_MakeAvailable(cpp_httplib)

# ---- Внутренние крейты YV в точном топологическом порядке DAG ----

# Уровень 0: базовые крейты без внутренних зависимостей
add_subdirectory(crates/yv-console)
add_subdirectory(crates/yv-fastid)
add_subdirectory(crates/yv-flags)
add_subdirectory(crates/yv-globfilter)
add_subdirectory(crates/yv-macros)
add_subdirectory(crates/yv-netrc)
add_subdirectory(crates/yv-once-map)
add_subdirectory(crates/yv-options-metadata)
add_subdirectory(crates/yv-performance-memory-allocator)
add_subdirectory(crates/yv-platform-tags)
add_subdirectory(crates/yv-redacted)
add_subdirectory(crates/yv-small-str)
add_subdirectory(crates/yv-static)
add_subdirectory(crates/yv-threads)
add_subdirectory(crates/yv-toml)
add_subdirectory(crates/yv-trampoline)
add_subdirectory(crates/yv-unix)
add_subdirectory(crates/yv-version)
add_subdirectory(crates/yv-windows)

# Уровень 1: платформы, ключи, PEP 440, ФС, логирование, оболочки
add_subdirectory(crates/yv-platform)
add_subdirectory(crates/yv-keyring)
add_subdirectory(crates/yv-normalize)
add_subdirectory(crates/yv-pep440)
add_subdirectory(crates/yv-cache-key)
add_subdirectory(crates/yv-dirs)
add_subdirectory(crates/yv-errors)
add_subdirectory(crates/yv-fs)
add_subdirectory(crates/yv-logging)
add_subdirectory(crates/yv-shell)

# Уровень 2: авторизация, метаданные кеша, имена дистрибутивов, PEP 508, редактирование TOML, Python-типы
add_subdirectory(crates/yv-auth)
add_subdirectory(crates/yv-cache-info)
add_subdirectory(crates/yv-distribution-filename)
add_subdirectory(crates/yv-git-types)
add_subdirectory(crates/yv-state)
add_subdirectory(crates/yv-warnings)
add_subdirectory(crates/yv-pep508)
add_subdirectory(crates/yv-project-edit)
add_subdirectory(crates/yv-python-types)
add_subdirectory(crates/yv-scripts)
add_subdirectory(crates/yv-trampoline-builder)
add_subdirectory(crates/yv-virtualenv)
add_subdirectory(crates/yv-sigstore)

# Уровень 3: кеш, распаковка, Git, типы PyPI, аудит, тестовая оснастка
add_subdirectory(crates/yv-cache)
add_subdirectory(crates/yv-extract)
add_subdirectory(crates/yv-command-support)
add_subdirectory(crates/yv-git)
add_subdirectory(crates/yv-preview)
add_subdirectory(crates/yv-pypi-types)
add_subdirectory(crates/yv-audit)
add_subdirectory(crates/yv-bin-install)
add_subdirectory(crates/yv-test)

# Уровень 4: сборка бэкенда, дистрибутивы, конфигурация, установка wheel, метаданные, CLI
add_subdirectory(crates/yv-build-backend)
add_subdirectory(crates/yv-distribution-types)
add_subdirectory(crates/yv-build)
add_subdirectory(crates/yv-configuration)
add_subdirectory(crates/yv-install-wheel)
add_subdirectory(crates/yv-metadata)
add_subdirectory(crates/yv-torch)
add_subdirectory(crates/yv-cli)

# Уровень 5: lockfile, требования, workspace, Python-интерпретатор, публикация, HTTP-клиент
add_subdirectory(crates/yv-lock)
add_subdirectory(crates/yv-requirements-txt)
add_subdirectory(crates/yv-workspace)
add_subdirectory(crates/yv-python-interpreter)
add_subdirectory(crates/yv-publish)
add_subdirectory(crates/yv-client)
add_subdirectory(crates/yv-resolver-types)
add_subdirectory(crates/yv-requirements)
add_subdirectory(crates/yv-python-managed)
add_subdirectory(crates/yv-tool)
add_subdirectory(crates/yv-types)
add_subdirectory(crates/yv-settings)

# Уровень 6: база дистрибутивов, PubGrub-резолвер, инсталлятор, поиск Python, build-frontend
add_subdirectory(crates/yv-distribution)
add_subdirectory(crates/yv-resolver)
add_subdirectory(crates/yv-installer)
add_subdirectory(crates/yv-python-discovery)
add_subdirectory(crates/yv-build-frontend)
add_subdirectory(crates/yv-python)

# Уровень 7: диспетчер сборок и операции высокого уровня (Wave 5B)
add_subdirectory(crates/yv-dispatch)
add_subdirectory(crates/yv-audit-operations)
add_subdirectory(crates/yv-resolve-operations)
add_subdirectory(crates/yv-install-operations)
add_subdirectory(crates/yv-lock-operations)
add_subdirectory(crates/yv-environment-operations)

# Уровень 8: командные крейты (Wave 6B)
add_subdirectory(crates/yv-workspace-commands)
add_subdirectory(crates/yv-publish-commands)
add_subdirectory(crates/yv-build-commands)
add_subdirectory(crates/yv-python-commands)
add_subdirectory(crates/yv-tool-commands)
add_subdirectory(crates/yv-pip-commands)
add_subdirectory(crates/yv-project-commands)

# ---- Основной исполняемый файл YV ----
add_subdirectory(crates/yv)

# ---- Тесты ----
enable_testing()
add_subdirectory(tests)
