# Архитектурные контракты и соглашения `yv` (C++20 порт `astral-sh/uv` 0.14.0)

Данный документ задаёт единые соглашения по именованию, пространствам имён, целям CMake, базовым типам и правилам реализации для всех крейтов `yv`.

## 1. Отображение крейтов и целей CMake

Каждый апстрим-крейт `crates/uv-<name>` отображается 1:1 в `crates/yv-<name>`:
- Имя цели CMake: `yv_<name_with_underscores>` (например, `crates/yv-distribution-filename` → `yv_distribution_filename`).
- Исключение: главный исполняемый файл — `crates/yv` → цель `yv`.
- Заголовки: `crates/yv-<name>/include/yv/<header>.hpp` (и подмодули `crates/yv-<name>/include/yv/<name>/<submod>.hpp`).
- Исходники: `crates/yv-<name>/src/*.cpp`.
- Все библиотеки — `STATIC` (или `INTERFACE` только для чисто шаблонно-заголовочных крейтов вроде `yv_macros`).
- Каждая библиотека экспортирует `target_include_directories(<target> PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)` и `target_compile_features(<target> PUBLIC cxx_std_20)`.

## 2. Единые пространства имён и базовые типы

Во избежание конфликтов типов (как было в старом `yv-resolver`, дублировавшем `yv::Version`):

- **Канонические типы в `namespace yv`**:
  - `yv::Version`, `yv::Operator`, `yv::Prerelease`, `yv::PrereleaseKind`, `yv::LocalSegment`, `yv::LocalVersion`, `yv::VersionSpecifier`, `yv::VersionSpecifiers`, `yv::VersionPattern`, `yv::LowerBound`, `yv::UpperBound`, `yv::VersionRanges` — определены **ТОЛЬКО** в `yv-pep440` (`"yv/pep440.hpp"`).
  - `yv::PackageName`, `yv::ExtraName`, `yv::GroupName`, `yv::PipGroupName`, `yv::DefaultExtras`, `yv::DefaultGroups`, `yv::InvalidNameError` — определены **ТОЛЬКО** в `yv-normalize` (`"yv/normalize.hpp"`).
  - `yv::Requirement`, `yv::MarkerTree`, `yv::MarkerEnvironment`, `yv::MarkerExpression`, `yv::MarkerValue*`, `yv::VersionOrUrl`, `yv::VerbatimUrl` — определены **ТОЛЬКО** в `yv-pep508` (`"yv/pep508.hpp"`).
  - `yv::SmallString` — в `yv-small-str` (`"yv/small_string.hpp"`).
  - `yv::DisplaySafeUrl`, `yv::DisplaySafeUrlError` — в `yv-redacted` (`"yv/redacted.hpp"`).
  - `yv::Error`, `yv::Hints`, `yv::Hint`, `yv::Diagnostic` — в `yv-errors` (`"yv/errors.hpp"`).
  - `yv::Flags` — в `yv-flags` (`"yv/flags.hpp"`).
  - `yv::OnceMap` — в `yv-once-map` (`"yv/once_map.hpp"`).
  - `yv::FastId` — в `yv-fastid` (`"yv/fastid.hpp"`).
  - `yv::Console` — в `yv-console` (`"yv/console.hpp"`).
  - `yv::PlatformTags` и детальные теги `yv::tags::*` — в `yv-platform-tags` (`"yv/platform_tags.hpp"`).

- **Пространства имён по подсистемам**:
  - `yv::statics` (`yv-static`, `"yv/static.hpp"`)
  - `yv::dirs` (`yv-dirs`, `"yv/dirs.hpp"`)
  - `yv::state` (`yv-state`, `"yv/state.hpp"`)
  - `yv::fs_util` (`yv-fs`, `"yv/fs.hpp"`) — **ВАЖНО**: не использовать `namespace fs = ...;` в глобальной области видимости заголовков! Только внутри `.cpp` или внутри `namespace yv::fs_util`.
  - `yv::unix_util` (`yv-unix`, `"yv/unix.hpp"`) — включая безопасный запуск подпроцессов `SubprocessResult run_command(const std::vector<std::string>& argv, ...)` на базе `posix_spawn`/`fork+execvp` (НИКАКОГО `std::system`!).
  - `yv::windows_util` (`yv-windows`, `"yv/windows.hpp"`)
  - `yv::threads` (`yv-threads`, `"yv/threads.hpp"`)
  - `yv::preview` (`yv-preview`, `"yv/preview.hpp"`)
  - `yv::globfilter` (`yv-globfilter`, `"yv/globfilter.hpp"`)
  - `yv::shell` (`yv-shell`, `"yv/shell.hpp"`)
  - `yv::platform` (`yv-platform`, `"yv/platform.hpp"`)
  - `yv::filename` (`yv-distribution-filename`, `"yv/distribution_filename.hpp"`)
  - `yv::netrc` (`yv-netrc`, `"yv/netrc.hpp"`)
  - `yv::keyring` (`yv-keyring`, `"yv/keyring.hpp"`)
  - `yv::auth` (`yv-auth`, `"yv/auth.hpp"`)
  - `yv::git` (`yv-git-types` `"yv/git_types.hpp"`, `yv-git` `"yv/git.hpp"`)
  - `yv::sigstore` (`yv-sigstore`, `"yv/sigstore.hpp"`)
  - `yv::pypi` (`yv-pypi-types`, `"yv/pypi_types.hpp"`)
  - `yv::extract` (`yv-extract`, `"yv/extract.hpp"`)
  - `yv::cache_key` (`yv-cache-key`, `"yv/cache_key.hpp"`)
  - `yv::cache_info` (`yv-cache-info`, `"yv/cache_info.hpp"`)
  - `yv::cache` (`yv-cache`, `"yv/cache.hpp"`)
  - `yv::dist` (`yv-distribution-types` `"yv/distribution_types.hpp"`, `yv-distribution` `"yv/distribution.hpp"`)
  - `yv::metadata` (`yv-metadata`, `"yv/metadata.hpp"`)
  - `yv::configuration` (`yv-configuration`, `"yv/configuration.hpp"`)
  - `yv::torch` (`yv-torch`, `"yv/torch.hpp"`)
  - `yv::settings` (`yv-settings`, `"yv/settings.hpp"`)
  - `yv::client` (`yv-client`, `"yv/client.hpp"`)
  - `yv::install` (`yv-install-wheel`, `"yv/install_wheel.hpp"`)
  - `yv::trampoline` / `yv::trampoline_builder` (`yv-trampoline`, `yv-trampoline-builder`)
  - `yv::build_backend` (`yv-build-backend`, `"yv/build_backend.hpp"`)
  - `yv::build_frontend` (`yv-build-frontend`, `"yv/build_frontend.hpp"`)
  - `yv::build` (`yv-build`, `"yv/build.hpp"`)
  - `yv::python` (`yv-python-types`, `yv-python-interpreter`, `yv-python-managed`, `yv-python-discovery`, `yv-python-commands`, `yv-python`)
  - `yv::virtualenv` (`yv-virtualenv`, `"yv/virtualenv.hpp"`)
  - `yv::workspace` (`yv-workspace`, `"yv/workspace.hpp"`)
  - `yv::project_edit` (`yv-project-edit`, `"yv/project_edit.hpp"`)
  - `yv::scripts` (`yv-scripts`, `"yv/scripts.hpp"`)
  - `yv::requirements_txt` (`yv-requirements-txt`, `"yv/requirements_txt.hpp"`)
  - `yv::requirements` (`yv-requirements`, `"yv/requirements.hpp"`)
  - `yv::bin_install` (`yv-bin-install`, `"yv/bin_install.hpp"` + совместимость `"yv/bin-install.hpp"`)
  - `yv::resolver` (`yv-resolver-types`, `yv-resolver`, `"yv/resolver.hpp"`)
  - `yv::lock` (`yv-lock`, `"yv/lock.hpp"`)
  - `yv::installer` (`yv-installer`, `"yv/installer.hpp"`)
  - `yv::tool` (`yv-tool`, `"yv/tool.hpp"`)
  - `yv::audit` (`yv-audit`, `"yv/audit.hpp"`)
  - `yv::publish` (`yv-publish`, `"yv/publish.hpp"`)
  - `yv::types` (`yv-types`, `"yv/types.hpp"`)
  - `yv::dispatch` (`yv-dispatch`, `"yv/dispatch.hpp"`)
  - `yv::command_support` (`yv-command-support`, `"yv/command_support.hpp"`)
  - `yv::ops` (`yv-resolve-operations`, `yv-install-operations`, `yv-lock-operations`, `yv-environment-operations`, `yv-audit-operations`)
  - `yv::commands` (`yv-pip-commands`, `yv-project-commands`, `yv-tool-commands`, `yv-build-commands`, `yv-publish-commands`, `yv-workspace-commands`)
  - `yv::cli` (`yv-cli`, `"yv/cli.hpp"`)

## 3. Системные и FetchContent зависимости

Доступные в CMake цели:
- `CURL::libcurl`
- `OpenSSL::SSL`, `OpenSSL::Crypto`
- `ZLIB::ZLIB`
- `Threads::Threads`
- `PkgConfig::LIBARCHIVE` (если найдена — в CI установлена `libarchive-dev`)
- `PkgConfig::LIBZSTD` (в CI установлена `libzstd-dev`)
- `PkgConfig::LIBLZMA` (в CI установлена `liblzma-dev`)
- `PkgConfig::LIBGIT2` (в CI установлена `libgit2-dev`)
- `BZip2::BZip2` (в CI установлена `libbz2-dev`)
- `nlohmann_json::nlohmann_json`
- `CLI11::CLI11`
- `spdlog::spdlog`
- `toml11::toml11`
- `httplib::httplib`

## 4. Общие правила качества

1. Без `std::system()` и без шелл-интерполяции в `popen()`. Для внешних процессов (например, `git`, `python3`, `keyring`) использовать безопасный `yv::unix_util::run_subprocess(argv, options)` с передачей массива аргументов напрямую в `execvp`/`posix_spawn`.
2. Без дублирования базовых типов между крейтами: `yv-resolver` обязан использовать `yv::Version` и `yv::VersionRanges` из `yv-pep440` и `yv::PackageName` из `yv-normalize`.
3. Обратная совместимость со старыми тестами в `tests/` сохраняется (или старые тесты расширяются до полноценного покрытия).
4. Все комментарии в коде — на русском языке; все идентификаторы, CLI-опции и тексты ошибок — на английском (паритет с `uv`).
