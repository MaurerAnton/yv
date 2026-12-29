#pragma once

#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_set>

namespace yv::statics {

/// Все константы переменных окружения (287 из upstream uv-static + расширения YV_* и системные).
struct EnvVars {
    static constexpr std::string_view UV = "UV";
    static constexpr std::string_view RUFF = "RUFF";
    static constexpr std::string_view TY = "TY";
    static constexpr std::string_view UV_OFFLINE = "UV_OFFLINE";
    static constexpr std::string_view UV_DEFAULT_INDEX = "UV_DEFAULT_INDEX";
    static constexpr std::string_view UV_INDEX = "UV_INDEX";
    static constexpr std::string_view UV_PROXY_INDEX = "UV_PROXY_INDEX";
    static constexpr std::string_view UV_DEFAULT_INDEX_IS_PROXY = "UV_DEFAULT_INDEX_IS_PROXY";
    static constexpr std::string_view UV_INDEX_URL = "UV_INDEX_URL";
    static constexpr std::string_view UV_EXTRA_INDEX_URL = "UV_EXTRA_INDEX_URL";
    static constexpr std::string_view UV_FIND_LINKS = "UV_FIND_LINKS";
    static constexpr std::string_view UV_NO_SOURCES = "UV_NO_SOURCES";
    static constexpr std::string_view UV_CACHE_DIR = "UV_CACHE_DIR";
    static constexpr std::string_view UV_CREDENTIALS_DIR = "UV_CREDENTIALS_DIR";
    static constexpr std::string_view UV_NO_CACHE = "UV_NO_CACHE";
    static constexpr std::string_view UV_RESOLUTION = "UV_RESOLUTION";
    static constexpr std::string_view UV_PRERELEASE = "UV_PRERELEASE";
    static constexpr std::string_view UV_FORK_STRATEGY = "UV_FORK_STRATEGY";
    static constexpr std::string_view UV_PIP_SYSTEM_PYTHON = "UV_PIP_SYSTEM_PYTHON";
    static constexpr std::string_view UV_SYSTEM_PYTHON = "UV_SYSTEM_PYTHON";
    static constexpr std::string_view UV_PYTHON = "UV_PYTHON";
    static constexpr std::string_view UV_BREAK_SYSTEM_PACKAGES = "UV_BREAK_SYSTEM_PACKAGES";
    static constexpr std::string_view UV_SYSTEM_CERTS = "UV_SYSTEM_CERTS";
    static constexpr std::string_view UV_TLS_CA_STORE = "UV_TLS_CA_STORE";
    static constexpr std::string_view UV_INDEX_STRATEGY = "UV_INDEX_STRATEGY";
    static constexpr std::string_view UV_REQUIRE_HASHES = "UV_REQUIRE_HASHES";
    static constexpr std::string_view UV_REQUIRE_BUILD_HASHES = "UV_REQUIRE_BUILD_HASHES";
    static constexpr std::string_view UV_REQUIRE_METADATA_RANGE_REQUESTS = "UV_REQUIRE_METADATA_RANGE_REQUESTS";
    static constexpr std::string_view UV_CONSTRAINT = "UV_CONSTRAINT";
    static constexpr std::string_view UV_BUILD_CONSTRAINT = "UV_BUILD_CONSTRAINT";
    static constexpr std::string_view UV_OVERRIDE = "UV_OVERRIDE";
    static constexpr std::string_view UV_EXCLUDE = "UV_EXCLUDE";
    static constexpr std::string_view UV_LINK_MODE = "UV_LINK_MODE";
    static constexpr std::string_view UV_NO_BUILD_ISOLATION = "UV_NO_BUILD_ISOLATION";
    static constexpr std::string_view UV_CUSTOM_COMPILE_COMMAND = "UV_CUSTOM_COMPILE_COMMAND";
    static constexpr std::string_view UV_KEYRING_PROVIDER = "UV_KEYRING_PROVIDER";
    static constexpr std::string_view UV_CONFIG_FILE = "UV_CONFIG_FILE";
    static constexpr std::string_view UV_NO_CONFIG = "UV_NO_CONFIG";
    static constexpr std::string_view UV_NO_SYSTEM_CONFIG = "UV_NO_SYSTEM_CONFIG";
    static constexpr std::string_view UV_ISOLATED = "UV_ISOLATED";
    static constexpr std::string_view UV_EXCLUDE_NEWER = "UV_EXCLUDE_NEWER";
    static constexpr std::string_view UV_PYTHON_PREFERENCE = "UV_PYTHON_PREFERENCE";
    static constexpr std::string_view UV_PYTHON_ARCH = "UV_PYTHON_ARCH";
    static constexpr std::string_view UV_MANAGED_PYTHON = "UV_MANAGED_PYTHON";
    static constexpr std::string_view UV_NO_MANAGED_PYTHON = "UV_NO_MANAGED_PYTHON";
    static constexpr std::string_view UV_PYTHON_DOWNLOADS = "UV_PYTHON_DOWNLOADS";
    static constexpr std::string_view UV_LIBC = "UV_LIBC";
    static constexpr std::string_view UV_COMPILE_BYTECODE = "UV_COMPILE_BYTECODE";
    static constexpr std::string_view UV_COMPILE_BYTECODE_TIMEOUT = "UV_COMPILE_BYTECODE_TIMEOUT";
    static constexpr std::string_view UV_NO_EDITABLE = "UV_NO_EDITABLE";
    static constexpr std::string_view UV_DEV = "UV_DEV";
    static constexpr std::string_view UV_NO_DEV = "UV_NO_DEV";
    static constexpr std::string_view UV_NO_GROUP = "UV_NO_GROUP";
    static constexpr std::string_view UV_NO_DEFAULT_GROUPS = "UV_NO_DEFAULT_GROUPS";
    static constexpr std::string_view UV_NO_INSTALL_PROJECT = "UV_NO_INSTALL_PROJECT";
    static constexpr std::string_view UV_NO_INSTALL_WORKSPACE = "UV_NO_INSTALL_WORKSPACE";
    static constexpr std::string_view UV_NO_INSTALL_LOCAL = "UV_NO_INSTALL_LOCAL";
    static constexpr std::string_view UV_ONLY_INSTALL_PROJECT = "UV_ONLY_INSTALL_PROJECT";
    static constexpr std::string_view UV_ONLY_INSTALL_WORKSPACE = "UV_ONLY_INSTALL_WORKSPACE";
    static constexpr std::string_view UV_ONLY_INSTALL_LOCAL = "UV_ONLY_INSTALL_LOCAL";
    static constexpr std::string_view UV_NO_BINARY = "UV_NO_BINARY";
    static constexpr std::string_view UV_NO_BINARY_PACKAGE = "UV_NO_BINARY_PACKAGE";
    static constexpr std::string_view UV_NO_BUILD = "UV_NO_BUILD";
    static constexpr std::string_view UV_NO_BUILD_PACKAGE = "UV_NO_BUILD_PACKAGE";
    static constexpr std::string_view UV_NO_SOURCES_PACKAGE = "UV_NO_SOURCES_PACKAGE";
    static constexpr std::string_view UV_PUBLISH_URL = "UV_PUBLISH_URL";
    static constexpr std::string_view UV_PUBLISH_TOKEN = "UV_PUBLISH_TOKEN";
    static constexpr std::string_view UV_PUBLISH_INDEX = "UV_PUBLISH_INDEX";
    static constexpr std::string_view UV_PUBLISH_USERNAME = "UV_PUBLISH_USERNAME";
    static constexpr std::string_view UV_PUBLISH_PASSWORD = "UV_PUBLISH_PASSWORD";
    static constexpr std::string_view UV_PUBLISH_CHECK_URL = "UV_PUBLISH_CHECK_URL";
    static constexpr std::string_view UV_PUBLISH_ATTESTATIONS = "UV_PUBLISH_ATTESTATIONS";
    static constexpr std::string_view UV_PUBLISH_NO_ATTESTATIONS = "UV_PUBLISH_NO_ATTESTATIONS";
    static constexpr std::string_view UV_NO_SYNC = "UV_NO_SYNC";
    static constexpr std::string_view UV_LOCKED = "UV_LOCKED";
    static constexpr std::string_view UV_FROZEN = "UV_FROZEN";
    static constexpr std::string_view UV_PREVIEW = "UV_PREVIEW";
    static constexpr std::string_view UV_PREVIEW_FEATURES = "UV_PREVIEW_FEATURES";
    static constexpr std::string_view UV_VARIANTS_TARGET = "UV_VARIANTS_TARGET";
    static constexpr std::string_view UV_GITHUB_TOKEN = "UV_GITHUB_TOKEN";
    static constexpr std::string_view UV_NO_VERIFY_HASHES = "UV_NO_VERIFY_HASHES";
    static constexpr std::string_view UV_INSECURE_HOST = "UV_INSECURE_HOST";
    static constexpr std::string_view UV_INSECURE_NO_ZIP_VALIDATION = "UV_INSECURE_NO_ZIP_VALIDATION";
    static constexpr std::string_view UV_CONCURRENT_DOWNLOADS = "UV_CONCURRENT_DOWNLOADS";
    static constexpr std::string_view UV_CONCURRENT_BUILDS = "UV_CONCURRENT_BUILDS";
    static constexpr std::string_view UV_CONCURRENT_INSTALLS = "UV_CONCURRENT_INSTALLS";
    static constexpr std::string_view UV_CONCURRENT_CACHE_READS = "UV_CONCURRENT_CACHE_READS";
    static constexpr std::string_view UV_NO_PROGRESS = "UV_NO_PROGRESS";
    static constexpr std::string_view UV_TOOL_DIR = "UV_TOOL_DIR";
    static constexpr std::string_view UV_TOOL_BIN_DIR = "UV_TOOL_BIN_DIR";
    static constexpr std::string_view UV_INIT_BARE = "UV_INIT_BARE";
    static constexpr std::string_view UV_INIT_BUILD_BACKEND = "UV_INIT_BUILD_BACKEND";
    static constexpr std::string_view UV_PROJECT_ENVIRONMENT = "UV_PROJECT_ENVIRONMENT";
    static constexpr std::string_view UV_PYTHON_BIN_DIR = "UV_PYTHON_BIN_DIR";
    static constexpr std::string_view UV_PYTHON_INSTALL_DIR = "UV_PYTHON_INSTALL_DIR";
    static constexpr std::string_view UV_PYTHON_INSTALL_BIN = "UV_PYTHON_INSTALL_BIN";
    static constexpr std::string_view UV_PYTHON_INSTALL_REGISTRY = "UV_PYTHON_INSTALL_REGISTRY";
    static constexpr std::string_view UV_PYTHON_NO_REGISTRY = "UV_PYTHON_NO_REGISTRY";
    static constexpr std::string_view UV_PYTHON_DOWNLOADS_JSON_URL = "UV_PYTHON_DOWNLOADS_JSON_URL";
    static constexpr std::string_view UV_PYTHON_CACHE_DIR = "UV_PYTHON_CACHE_DIR";
    static constexpr std::string_view UV_PYTHON_INSTALL_MIRROR = "UV_PYTHON_INSTALL_MIRROR";
    static constexpr std::string_view UV_PYPY_INSTALL_MIRROR = "UV_PYPY_INSTALL_MIRROR";
    static constexpr std::string_view UV_GRAALPY_INSTALL_MIRROR = "UV_GRAALPY_INSTALL_MIRROR";
    static constexpr std::string_view UV_PYODIDE_INSTALL_MIRROR = "UV_PYODIDE_INSTALL_MIRROR";
    static constexpr std::string_view UV_PYTHON_CPYTHON_BUILD = "UV_PYTHON_CPYTHON_BUILD";
    static constexpr std::string_view UV_PYTHON_PYPY_BUILD = "UV_PYTHON_PYPY_BUILD";
    static constexpr std::string_view UV_PYTHON_GRAALPY_BUILD = "UV_PYTHON_GRAALPY_BUILD";
    static constexpr std::string_view UV_PYTHON_PYODIDE_BUILD = "UV_PYTHON_PYODIDE_BUILD";
    static constexpr std::string_view UV_VENV_CLEAR = "UV_VENV_CLEAR";
    static constexpr std::string_view UV_VENV_RELOCATABLE = "UV_VENV_RELOCATABLE";
    static constexpr std::string_view UV_VENV_SEED = "UV_VENV_SEED";
    static constexpr std::string_view UV_PYTHON_SEARCH_PATH = "UV_PYTHON_SEARCH_PATH";
    static constexpr std::string_view UV_SHOW_RESOLUTION = "UV_SHOW_RESOLUTION";
    static constexpr std::string_view UV_UPDATE_SCHEMA = "UV_UPDATE_SCHEMA";
    static constexpr std::string_view UV_NO_WRAP = "UV_NO_WRAP";
    static constexpr std::string_view UV_MALWARE_CHECK = "UV_MALWARE_CHECK";
    static constexpr std::string_view UV_MALWARE_CHECK_URL = "UV_MALWARE_CHECK_URL";
    static constexpr std::string_view UV_COMMIT_HASH = "UV_COMMIT_HASH";
    static constexpr std::string_view UV_COMMIT_SHORT_HASH = "UV_COMMIT_SHORT_HASH";
    static constexpr std::string_view UV_COMMIT_DATE = "UV_COMMIT_DATE";
    static constexpr std::string_view UV_LAST_TAG = "UV_LAST_TAG";
    static constexpr std::string_view UV_LAST_TAG_DISTANCE = "UV_LAST_TAG_DISTANCE";
    static constexpr std::string_view UV_INTERNAL__PARENT_INTERPRETER = "UV_INTERNAL__PARENT_INTERPRETER";
    static constexpr std::string_view UV_INTERNAL__BUILD_DIR = "UV_INTERNAL__BUILD_DIR";
    static constexpr std::string_view UV_INTERNAL__BUILD_GIT_INFO = "UV_INTERNAL__BUILD_GIT_INFO";
    static constexpr std::string_view UV_INTERNAL__SHOW_DERIVATION_TREE = "UV_INTERNAL__SHOW_DERIVATION_TREE";
    static constexpr std::string_view UV_INTERNAL__TEST_DIR = "UV_INTERNAL__TEST_DIR";
    static constexpr std::string_view UV_INTERNAL__TEST_RUST_LOG = "UV_INTERNAL__TEST_RUST_LOG";
    static constexpr std::string_view UV_INTERNAL__TEST_COW_FS = "UV_INTERNAL__TEST_COW_FS";
    static constexpr std::string_view UV_INTERNAL__TEST_NOCOW_FS = "UV_INTERNAL__TEST_NOCOW_FS";
    static constexpr std::string_view UV_INTERNAL__TEST_ALT_FS = "UV_INTERNAL__TEST_ALT_FS";
    static constexpr std::string_view UV_INTERNAL__TEST_SMB_FS = "UV_INTERNAL__TEST_SMB_FS";
    static constexpr std::string_view UV_INTERNAL__TEST_LOWLINKS_FS = "UV_INTERNAL__TEST_LOWLINKS_FS";
    static constexpr std::string_view UV_INTERNAL__TEST_PYTHON_MANAGED = "UV_INTERNAL__TEST_PYTHON_MANAGED";
    static constexpr std::string_view UV_INTERNAL__TEST_LFS_DISABLED = "UV_INTERNAL__TEST_LFS_DISABLED";
    static constexpr std::string_view UV_INTERNAL__TEST_NO_HTTP_RETRY_DELAY = "UV_INTERNAL__TEST_NO_HTTP_RETRY_DELAY";
    static constexpr std::string_view UV_INTERNAL__TEST_NO_CLI_PROGRESS = "UV_INTERNAL__TEST_NO_CLI_PROGRESS";
    static constexpr std::string_view UV_INTERNAL__TEST_CURRENT_TIMESTAMP = "UV_INTERNAL__TEST_CURRENT_TIMESTAMP";
    static constexpr std::string_view UV_INTERNAL__TEST_AVAILABLE_VERSION_CUTOFF = "UV_INTERNAL__TEST_AVAILABLE_VERSION_CUTOFF";
    static constexpr std::string_view XDG_CONFIG_DIRS = "XDG_CONFIG_DIRS";
    static constexpr std::string_view SYSTEMDRIVE = "SYSTEMDRIVE";
    static constexpr std::string_view APPDATA = "APPDATA";
    static constexpr std::string_view USERPROFILE = "USERPROFILE";
    static constexpr std::string_view XDG_CONFIG_HOME = "XDG_CONFIG_HOME";
    static constexpr std::string_view XDG_CACHE_HOME = "XDG_CACHE_HOME";
    static constexpr std::string_view XDG_DATA_HOME = "XDG_DATA_HOME";
    static constexpr std::string_view XDG_BIN_HOME = "XDG_BIN_HOME";
    static constexpr std::string_view SSL_CERT_FILE = "SSL_CERT_FILE";
    static constexpr std::string_view SSL_CERT_DIR = "SSL_CERT_DIR";
    static constexpr std::string_view SSL_CLIENT_CERT = "SSL_CLIENT_CERT";
    static constexpr std::string_view HTTP_PROXY = "HTTP_PROXY";
    static constexpr std::string_view HTTPS_PROXY = "HTTPS_PROXY";
    static constexpr std::string_view ALL_PROXY = "ALL_PROXY";
    static constexpr std::string_view NO_PROXY = "NO_PROXY";
    static constexpr std::string_view UV_UPLOAD_HTTP_TIMEOUT = "UV_UPLOAD_HTTP_TIMEOUT";
    static constexpr std::string_view UV_HTTP_TIMEOUT = "UV_HTTP_TIMEOUT";
    static constexpr std::string_view UV_HTTP_CONNECT_TIMEOUT = "UV_HTTP_CONNECT_TIMEOUT";
    static constexpr std::string_view UV_HTTP_RETRIES = "UV_HTTP_RETRIES";
    static constexpr std::string_view UV_REQUEST_TIMEOUT = "UV_REQUEST_TIMEOUT";
    static constexpr std::string_view HTTP_TIMEOUT = "HTTP_TIMEOUT";
    static constexpr std::string_view PYC_INVALIDATION_MODE = "PYC_INVALIDATION_MODE";
    static constexpr std::string_view VIRTUAL_ENV = "VIRTUAL_ENV";
    static constexpr std::string_view CONDA_PREFIX = "CONDA_PREFIX";
    static constexpr std::string_view CONDA_DEFAULT_ENV = "CONDA_DEFAULT_ENV";
    static constexpr std::string_view CONDA_ROOT = "_CONDA_ROOT";
    static constexpr std::string_view DEPENDABOT = "DEPENDABOT";
    static constexpr std::string_view VIRTUAL_ENV_DISABLE_PROMPT = "VIRTUAL_ENV_DISABLE_PROMPT";
    static constexpr std::string_view PROMPT = "PROMPT";
    static constexpr std::string_view NU_VERSION = "NU_VERSION";
    static constexpr std::string_view FISH_VERSION = "FISH_VERSION";
    static constexpr std::string_view BASH_VERSION = "BASH_VERSION";
    static constexpr std::string_view ZSH_VERSION = "ZSH_VERSION";
    static constexpr std::string_view ZDOTDIR = "ZDOTDIR";
    static constexpr std::string_view KSH_VERSION = "KSH_VERSION";
    static constexpr std::string_view PS_MODULE_PATH = "PSModulePath";
    static constexpr std::string_view MACOSX_DEPLOYMENT_TARGET = "MACOSX_DEPLOYMENT_TARGET";
    static constexpr std::string_view IPHONEOS_DEPLOYMENT_TARGET = "IPHONEOS_DEPLOYMENT_TARGET";
    static constexpr std::string_view ANDROID_API_LEVEL = "ANDROID_API_LEVEL";
    static constexpr std::string_view NO_COLOR = "NO_COLOR";
    static constexpr std::string_view FORCE_COLOR = "FORCE_COLOR";
    static constexpr std::string_view CLICOLOR_FORCE = "CLICOLOR_FORCE";
    static constexpr std::string_view PATH = "PATH";
    static constexpr std::string_view HOME = "HOME";
    static constexpr std::string_view SHELL = "SHELL";
    static constexpr std::string_view PWD = "PWD";
    static constexpr std::string_view LOCALAPPDATA = "LOCALAPPDATA";
    static constexpr std::string_view GIT_DIR = "GIT_DIR";
    static constexpr std::string_view GIT_WORK_TREE = "GIT_WORK_TREE";
    static constexpr std::string_view GIT_INDEX_FILE = "GIT_INDEX_FILE";
    static constexpr std::string_view GIT_OBJECT_DIRECTORY = "GIT_OBJECT_DIRECTORY";
    static constexpr std::string_view GIT_ALTERNATE_OBJECT_DIRECTORIES = "GIT_ALTERNATE_OBJECT_DIRECTORIES";
    static constexpr std::string_view GIT_SSL_NO_VERIFY = "GIT_SSL_NO_VERIFY";
    static constexpr std::string_view GIT_ALLOW_PROTOCOL = "GIT_ALLOW_PROTOCOL";
    static constexpr std::string_view GIT_SSH_COMMAND = "GIT_SSH_COMMAND";
    static constexpr std::string_view GIT_TERMINAL_PROMPT = "GIT_TERMINAL_PROMPT";
    static constexpr std::string_view GIT_LFS_SKIP_SMUDGE = "GIT_LFS_SKIP_SMUDGE";
    static constexpr std::string_view GIT_CONFIG_GLOBAL = "GIT_CONFIG_GLOBAL";
    static constexpr std::string_view GIT_CEILING_DIRECTORIES = "GIT_CEILING_DIRECTORIES";
    static constexpr std::string_view GIT_COMMON_DIR = "GIT_COMMON_DIR";
    static constexpr std::string_view GITHUB_ACTIONS = "GITHUB_ACTIONS";
    static constexpr std::string_view GITLAB_CI = "GITLAB_CI";
    static constexpr std::string_view PYPI_ID_TOKEN = "PYPI_ID_TOKEN";
    static constexpr std::string_view SIGSTORE_ID_TOKEN = "SIGSTORE_ID_TOKEN";
    static constexpr std::string_view TESTPYPI_ID_TOKEN = "TESTPYPI_ID_TOKEN";
    static constexpr std::string_view PYTHONIOENCODING = "PYTHONIOENCODING";
    static constexpr std::string_view PYTHONUNBUFFERED = "PYTHONUNBUFFERED";
    static constexpr std::string_view PYTHONUTF8 = "PYTHONUTF8";
    static constexpr std::string_view PYTHONPATH = "PYTHONPATH";
    static constexpr std::string_view PYTHONHOME = "PYTHONHOME";
    static constexpr std::string_view PYTHONEXECUTABLE = "PYTHONEXECUTABLE";
    static constexpr std::string_view PYVENV_LAUNCHER = "__PYVENV_LAUNCHER__";
    static constexpr std::string_view ENV_LC_ALL = "LC_ALL";
    static constexpr std::string_view CI = "CI";
    static constexpr std::string_view BUILD_BUILDID = "BUILD_BUILDID";
    static constexpr std::string_view BUILD_ID = "BUILD_ID";
    static constexpr std::string_view PIP_IS_CI = "PIP_IS_CI";
    static constexpr std::string_view NETRC = "NETRC";
    static constexpr std::string_view PAGER = "PAGER";
    static constexpr std::string_view JPY_SESSION_NAME = "JPY_SESSION_NAME";
    static constexpr std::string_view TRACING_DURATIONS_TEST_ROOT = "TRACING_DURATIONS_TEST_ROOT";
    static constexpr std::string_view TRACING_DURATIONS_FILE = "TRACING_DURATIONS_FILE";
    static constexpr std::string_view TARGET = "TARGET";
    static constexpr std::string_view RUST_LOG = "RUST_LOG";
    static constexpr std::string_view RUST_BACKTRACE = "RUST_BACKTRACE";
    static constexpr std::string_view UV_LOG_CONTEXT = "UV_LOG_CONTEXT";
    static constexpr std::string_view UV_STACK_SIZE = "UV_STACK_SIZE";
    static constexpr std::string_view RUST_MIN_STACK = "RUST_MIN_STACK";
    static constexpr std::string_view CARGO_MANIFEST_DIR = "CARGO_MANIFEST_DIR";
    static constexpr std::string_view PROFILE = "PROFILE";
    static constexpr std::string_view CARGO_TARGET_DIR = "CARGO_TARGET_DIR";
    static constexpr std::string_view CARGO_CFG_WINDOWS = "CARGO_CFG_WINDOWS";
    static constexpr std::string_view OUT_DIR = "OUT_DIR";
    static constexpr std::string_view URL = "URL";
    static constexpr std::string_view FILE_PATH = "FILE_PATH";
    static constexpr std::string_view HATCH_PATH = "HATCH_PATH";
    static constexpr std::string_view BLACK_PATH = "BLACK_PATH";
    static constexpr std::string_view ROOT_PATH = "ROOT_PATH";
    static constexpr std::string_view EXPECTED_ANYIO_VERSION = "EXPECTED_ANYIO_VERSION";
    static constexpr std::string_view KEYRING_TEST_CREDENTIALS = "KEYRING_TEST_CREDENTIALS";
    static constexpr std::string_view UV_INDEX_MY_INDEX_USERNAME = "UV_INDEX_MY_INDEX_USERNAME";
    static constexpr std::string_view UV_INDEX_MY_INDEX_PASSWORD = "UV_INDEX_MY_INDEX_PASSWORD";
    static constexpr std::string_view UV_GITHUB_FAST_PATH_URL = "UV_GITHUB_FAST_PATH_URL";
    static constexpr std::string_view UV_ENV_FILE = "UV_ENV_FILE";
    static constexpr std::string_view UV_NO_ENV_FILE = "UV_NO_ENV_FILE";
    static constexpr std::string_view UV_INSTALLER_GITHUB_BASE_URL = "UV_INSTALLER_GITHUB_BASE_URL";
    static constexpr std::string_view UV_INSTALLER_GHE_BASE_URL = "UV_INSTALLER_GHE_BASE_URL";
    static constexpr std::string_view UV_INSTALL_DIR = "UV_INSTALL_DIR";
    static constexpr std::string_view UV_UNMANAGED_INSTALL = "UV_UNMANAGED_INSTALL";
    static constexpr std::string_view UV_DOWNLOAD_URL = "UV_DOWNLOAD_URL";
    static constexpr std::string_view UV_NO_MODIFY_PATH = "UV_NO_MODIFY_PATH";
    static constexpr std::string_view UV_NO_INSTALLER_METADATA = "UV_NO_INSTALLER_METADATA";
    static constexpr std::string_view UV_GIT_LFS = "UV_GIT_LFS";
    static constexpr std::string_view UV_RUN_RLIMIT_NOFILE = "UV_RUN_RLIMIT_NOFILE";
    static constexpr std::string_view UV_RUN_RECURSION_DEPTH = "UV_RUN_RECURSION_DEPTH";
    static constexpr std::string_view UV_RUN_MAX_RECURSION_DEPTH = "UV_RUN_MAX_RECURSION_DEPTH";
    static constexpr std::string_view COLUMNS = "COLUMNS";
    static constexpr std::string_view UV_CUDA_DRIVER_VERSION = "UV_CUDA_DRIVER_VERSION";
    static constexpr std::string_view NV_VARIANT_PROVIDER_FORCE_CUDA_DRIVER_VERSION = "NV_VARIANT_PROVIDER_FORCE_CUDA_DRIVER_VERSION";
    static constexpr std::string_view NV_VARIANT_PROVIDER_FORCE_SM_ARCH = "NV_VARIANT_PROVIDER_FORCE_SM_ARCH";
    static constexpr std::string_view TPU_VARIANT_PROVIDER_FORCE_PRESENT = "TPU_VARIANT_PROVIDER_FORCE_PRESENT";
    static constexpr std::string_view UV_AMD_GPU_ARCHITECTURE = "UV_AMD_GPU_ARCHITECTURE";
    static constexpr std::string_view UV_TORCH_BACKEND = "UV_TORCH_BACKEND";
    static constexpr std::string_view UV_PROJECT = "UV_PROJECT";
    static constexpr std::string_view UV_NO_PROJECT = "UV_NO_PROJECT";
    static constexpr std::string_view UV_WORKING_DIR = "UV_WORKING_DIR";
    static constexpr std::string_view UV_WORKING_DIRECTORY = "UV_WORKING_DIRECTORY";
    static constexpr std::string_view UV_NO_GITHUB_FAST_PATH = "UV_NO_GITHUB_FAST_PATH";
    static constexpr std::string_view HF_TOKEN = "HF_TOKEN";
    static constexpr std::string_view UV_NO_HF_TOKEN = "UV_NO_HF_TOKEN";
    static constexpr std::string_view UV_S3_ENDPOINT_URL = "UV_S3_ENDPOINT_URL";
    static constexpr std::string_view UV_GCS_ENDPOINT_URL = "UV_GCS_ENDPOINT_URL";
    static constexpr std::string_view UV_AZURE_ENDPOINT_URL = "UV_AZURE_ENDPOINT_URL";
    static constexpr std::string_view PYX_API_KEY = "PYX_API_KEY";
    static constexpr std::string_view UV_API_KEY = "UV_API_KEY";
    static constexpr std::string_view PYX_AUTH_TOKEN = "PYX_AUTH_TOKEN";
    static constexpr std::string_view UV_AUTH_TOKEN = "UV_AUTH_TOKEN";
    static constexpr std::string_view AWS_REGION = "AWS_REGION";
    static constexpr std::string_view AWS_DEFAULT_REGION = "AWS_DEFAULT_REGION";
    static constexpr std::string_view AWS_ACCESS_KEY_ID = "AWS_ACCESS_KEY_ID";
    static constexpr std::string_view AWS_SECRET_ACCESS_KEY = "AWS_SECRET_ACCESS_KEY";
    static constexpr std::string_view AWS_SESSION_TOKEN = "AWS_SESSION_TOKEN";
    static constexpr std::string_view AWS_PROFILE = "AWS_PROFILE";
    static constexpr std::string_view AWS_CONFIG_FILE = "AWS_CONFIG_FILE";
    static constexpr std::string_view AWS_SHARED_CREDENTIALS_FILE = "AWS_SHARED_CREDENTIALS_FILE";
    static constexpr std::string_view UV_SKIP_WHEEL_FILENAME_CHECK = "UV_SKIP_WHEEL_FILENAME_CHECK";
    static constexpr std::string_view UV_HIDE_BUILD_OUTPUT = "UV_HIDE_BUILD_OUTPUT";
    static constexpr std::string_view UV_LOCK_TIMEOUT = "UV_LOCK_TIMEOUT";
    static constexpr std::string_view YV = "YV";
    static constexpr std::string_view YV_CONFIG_FILE = "YV_CONFIG_FILE";
    static constexpr std::string_view YV_CACHE_DIR = "YV_CACHE_DIR";
    static constexpr std::string_view YV_PREVIEW_FEATURES = "YV_PREVIEW_FEATURES";
    static constexpr std::string_view YV_LOG = "YV_LOG";
    static constexpr std::string_view YV_STACK_SIZE = "YV_STACK_SIZE";
    static constexpr std::string_view YV_CONCURRENT_DOWNLOADS = "YV_CONCURRENT_DOWNLOADS";
    static constexpr std::string_view YV_CONCURRENT_INSTALLS = "YV_CONCURRENT_INSTALLS";
    static constexpr std::string_view YV_CONCURRENT_BUILDS = "YV_CONCURRENT_BUILDS";
    static constexpr std::string_view YV_CONCURRENT_JOBS = "YV_CONCURRENT_JOBS";
    static constexpr std::string_view YV_OFFLINE = "YV_OFFLINE";
    static constexpr std::string_view YV_NO_CACHE = "YV_NO_CACHE";
    static constexpr std::string_view YV_LINK_MODE = "YV_LINK_MODE";
    static constexpr std::string_view YV_LOCK_TIMEOUT = "YV_LOCK_TIMEOUT";
    static constexpr std::string_view YV_STATE_DIR = "YV_STATE_DIR";
    static constexpr std::string_view YV_TOOLS_DIR = "YV_TOOLS_DIR";
    static constexpr std::string_view YV_PYTHON_DIR = "YV_PYTHON_DIR";
    static constexpr std::string_view YV_CREDENTIALS_DIR = "YV_CREDENTIALS_DIR";
    static constexpr std::string_view YV_DEFAULT_INDEX = "YV_DEFAULT_INDEX";
    static constexpr std::string_view YV_INDEX_URL = "YV_INDEX_URL";
    static constexpr std::string_view YV_EXTRA_INDEX_URL = "YV_EXTRA_INDEX_URL";
    static constexpr std::string_view YV_FIND_LINKS = "YV_FIND_LINKS";
    static constexpr std::string_view CLICOLOR = "CLICOLOR";
    static constexpr std::string_view TERM = "TERM";
    static constexpr std::string_view XDG_STATE_HOME = "XDG_STATE_HOME";
    static constexpr std::string_view MACOS_CACHE_DIR = "MACOS_CACHE_DIR";
    static constexpr std::string_view UV_CONCURRENT_JOBS = "UV_CONCURRENT_JOBS";
    static constexpr std::string_view UV_STATE_DIR = "UV_STATE_DIR";
    static constexpr std::string_view UV_TOOLS_DIR = "UV_TOOLS_DIR";
    static constexpr std::string_view UV_PYTHON_DIR = "UV_PYTHON_DIR";
    static constexpr std::string_view UV_CACHE_TAG = "UV_CACHE_TAG";
    static constexpr std::string_view UV_CUSTOM_CACHE_KEY = "UV_CUSTOM_CACHE_KEY";
    static constexpr std::string_view UV_NO_HARDLINKS = "UV_NO_HARDLINKS";
    static constexpr std::string_view UV_SKIP_LOCK_CHECK = "UV_SKIP_LOCK_CHECK";
    static constexpr std::string_view UV_LOG = "UV_LOG";
    static constexpr std::string_view UV_ASTRAL_MIRROR_URL = "UV_ASTRAL_MIRROR_URL";
    static constexpr std::string_view YV_PREVIEW = "YV_PREVIEW";
};

// === Astral mirror support ===

constexpr std::string_view ASTRAL_MIRROR_BASE_URL = "https://releases.astral.sh";

/// Прочитать пользовательский URL зеркала Astral из окружения (UV_* или YV_*).
inline std::optional<std::string> astral_mirror_url_from_env() {
    const char* uv_val = std::getenv(EnvVars::UV_ASTRAL_MIRROR_URL.data());
    if (uv_val && uv_val[0] != '\0') return std::string(uv_val);
    const char* yv_val = std::getenv("YV_ASTRAL_MIRROR_URL");
    if (yv_val && yv_val[0] != '\0') return std::string(yv_val);
    return std::nullopt;
}

/// Эффективный базовый URL зеркала Astral (обрезает завершающий '/').
inline std::string astral_mirror_base_url(std::optional<std::string_view> astral_mirror_url = std::nullopt) {
    if (astral_mirror_url && !astral_mirror_url->empty()) {
        std::string s(*astral_mirror_url);
        while (!s.empty() && s.back() == '/') s.pop_back();
        return s;
    }
    return std::string(ASTRAL_MIRROR_BASE_URL);
}

/// Отфильтровать пустой URL пользовательского зеркала.
inline std::optional<std::string_view> custom_astral_mirror_url(std::optional<std::string_view> url) {
    if (url && !url->empty()) return url;
    return std::nullopt;
}

// === Ошибка разбора переменной окружения ===

/// Описание ошибки разбора переменной окружения (аналог InvalidEnvironmentVariable).
struct InvalidEnvironmentVariable : public std::runtime_error {
    std::string name;
    std::string value;
    std::string err;

    InvalidEnvironmentVariable(std::string n, std::string v, std::string e)
        : std::runtime_error("Failed to parse environment variable `" + n +
                             "` with invalid value `" + v + "`: " + e)
        , name(std::move(n))
        , value(std::move(v))
        , err(std::move(e)) {}
};

/// Прочитать переменную окружения с приоритетом UV_* и откатом на YV_* (если UV_* не задана).
std::optional<std::string> get_env_with_yv_fallback(std::string_view uv_name,
                                                    std::string_view yv_name);

/// Разобрать булеву переменную окружения (y/yes/t/true/on/1 vs n/no/f/false/off/0).
/// Возвращает std::nullopt, если переменная не задана; бросает InvalidEnvironmentVariable при неверном значении.
std::optional<bool> parse_boolish_environment_variable(std::string_view name);

/// Разобрать целочисленную беззнаковую переменную окружения (usize).
std::optional<std::size_t> parse_usize_environment_variable(std::string_view name);

/// Разобрать длительность из переменной окружения (секунды или с суффиксами ms/s/m/h).
std::optional<std::chrono::milliseconds> parse_duration_environment_variable(std::string_view name);

/// Прочитать строковую переменную окружения (пустая переменная возвращает std::nullopt).
std::optional<std::string> parse_string_environment_variable(std::string_view name);

/// Проверить, является ли нормализованное имя пакета модулем стандартной библиотеки Python.
bool is_known_standard_library_package(uint8_t minor_version, std::string_view package);

} // namespace yv::statics
