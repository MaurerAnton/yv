# Архитектура `yv` (C++20 порт Astral `uv` v0.14.0)

`yv` воспроизводит модульную многокрейтовую архитектуру оригинального репозитория [`astral-sh/uv`](https://github.com/astral-sh/uv) (v0.14.0): каждая подсистема выделена в самостоятельную статическую библиотеку CMake в каталоге `crates/yv-*`, организованную в строгий ациклический граф зависимостей (**DAG**) из **9 топологических уровней (Уровни 0–8)** и финального исполняемого файла `crates/yv`.

---

## Топологическая схема DAG (91 крейт)

```mermaid
flowchart TD
    L0["Уровень 0: Базовые примитивы и ОС (19 крейтов)<br/>console, fastid, flags, globfilter, macros, netrc, once-map,<br/>options-metadata, allocator, platform-tags, redacted, small-str,<br/>static, threads, toml, trampoline, unix, version, windows"]
    L1["Уровень 1: Стандарты PEP 440, ФС, платформы (10 крейтов)<br/>platform, keyring, normalize, pep440, cache-key,<br/>dirs, errors, fs, logging, shell"]
    L2["Уровень 2: PEP 508, авторизация, Python-типы, venv (13 крейтов)<br/>auth, cache-info, distribution-filename, git-types, state,<br/>warnings, pep508, project-edit, python-types, scripts,<br/>trampoline-builder, virtualenv, sigstore"]
    L3["Уровень 3: Кэш, архивы, Git, PyPI, аудит (9 крейтов)<br/>cache, extract, command-support, git, preview,<br/>pypi-types, audit, bin-install, test"]
    L4["Уровень 4: Сборка, дистрибутивы, wheel-инсталлятор, CLI (8 крейтов)<br/>build-backend, distribution-types, build, configuration,<br/>install-wheel, metadata, torch, cli"]
    L5["Уровень 5: Lockfile, workspace, HTTP-клиент, настройки (12 крейтов)<br/>lock, requirements-txt, workspace, python-interpreter,<br/>publish, client, resolver-types, requirements,<br/>python-managed, tool, types, settings"]
    L6["Уровень 6: Резолвер, инсталлятор, база дистрибутивов (6 крейтов)<br/>distribution, resolver, installer,<br/>python-discovery, build-frontend, python"]
    L7["Уровень 7: Операционный слой высокого уровня (6 крейтов)<br/>dispatch, audit-operations, resolve-operations,<br/>install-operations, lock-operations, environment-operations"]
    L8["Уровень 8: Командные крейты (7 крейтов)<br/>workspace-commands, publish-commands, build-commands,<br/>python-commands, tool-commands, pip-commands, project-commands"]
    BIN["Исполняемый файл (1 крейт)<br/>crates/yv (CLI-бинарник yv / симлинк yvx)"]

    L0 --> L1 --> L2 --> L3 --> L4 --> L5 --> L6 --> L7 --> L8 --> BIN
```

---

## Полный каталог 91 крейта по уровням

### Уровень 0 — Базовые примитивы и платформенные адаптеры (19 крейтов)
| Крейт `yv` | Апстрим `uv` | Назначение |
|---|---|---|
| `yv-console` | `uv-console` | Управление терминалом, ANSI-цветами и прогрессом |
| `yv-fastid` | `uv-fastid` | Быстрые числовые идентификаторы и хэширование |
| `yv-flags` | `uv-flags` | Битовые флаги и перечисления состояния |
| `yv-globfilter` | `uv-globfilter` | Паттерны glob и фильтрация путей для сборки и воркспейсов |
| `yv-macros` | `uv-macros` | Утилитарные макросы компилятора (`YV_DEBUG_NOINLINE` и др.) |
| `yv-netrc` | `uv-netrc` | Парсер файлов `.netrc` (RFC/GNU-совместимый) |
| `yv-once-map` | `uv-once-map` | Потокобезопасная однократная инициализация значений по ключу |
| `yv-options-metadata` | `uv-options-metadata` | Метаданные опций конфигурации и генерация справки |
| `yv-performance-memory-allocator` | `uv-performance-memory-allocator` | Настройка аллокатора и пулов памяти |
| `yv-platform-tags` | `uv-platform-tags` | Теги совместимости колёс PEP 425 (manylinux/musllinux/macOS/Windows, ABI, Python tags) |
| `yv-redacted` | `uv-redacted` | `DisplaySafeUrl`, безопасное маскирование паролей/токенов в URL и логах |
| `yv-small-str` | `uv-small-str` | Компактные строки с SSO |
| `yv-static` | `uv-static` | Переменные окружения (`EnvVars`), ленивые глобальные константы |
| `yv-threads` | `uv-threads` | Пул потоков и параллельное выполнение задач |
| `yv-toml` | `uv-toml` | Базовая интеграция с `toml11` |
| `yv-trampoline` | `uv-trampoline` | Формат и метаданные исполняемых трамплинов скриптов |
| `yv-unix` | `uv-unix` | POSIX-процессы (`fork`/`execvp` без shell), сигналы, `RLIMIT_NOFILE`, права доступа |
| `yv-version` | `uv-version` | Версия бинарника (`0.14.0`) и метаданные сборки |
| `yv-windows` | `uv-windows` | Платформенные абстракции совместимости Windows-путей и кодировок |

### Уровень 1 — PEP 440, нормализация, ФС, платформы (10 крейтов)
| Крейт `yv` | Апстрим `uv` | Назначение |
|---|---|---|
| `yv-platform` | `uv-platform` | Целевая ОС, архитектура, libc (glibc/musl) и определение хост-платформы |
| `yv-keyring` | `uv-keyring` | Интеграция с системным хранилищем ключей (keyring provider) |
| `yv-normalize` | `uv-normalize` | Нормализация имён пакетов, extras, групп и дистрибутивов (PEP 503) |
| `yv-pep440` | `uv-pep440` | Полный парсер и компаратор версий PEP 440, спецификаторы и булева алгебра `VersionRanges` |
| `yv-cache-key` | `uv-cache-key` | Детерминированные ключи кэша (`CanonicalUrl`, `CacheKeyHasher`) |
| `yv-dirs` | `uv-dirs` | Каталоги XDG / пользовательского кэша, инструментов, Python и конфигов |
| `yv-errors` | `uv-errors` | Иерархия диагностических ошибок и кодов выхода |
| `yv-fs` | `uv-fs` | Атомарная запись, рекурсивное копирование, `hardlink`/`reflink`, файловые блокировки (`flock`) |
| `yv-logging` | `uv-logging` | Структурированное логирование на `spdlog` |
| `yv-shell` | `uv-shell` | Определение оболочек (`bash`, `zsh`, `fish`, `pwsh`, `nushell`, `csh`, `elvish`) и работа с `PATH` |

### Уровень 2 — PEP 508, авторизация, Python-типы, виртуальные окружения (13 крейтов)
| Крейт `yv` | Апстрим `uv` | Назначение |
|---|---|---|
| `yv-auth` | `uv-auth` | `AuthMiddleware`, `RealmRef`, `TextCredentialStore`, HTTP Basic/Bearer, PyPI/GCS/AWS токены |
| `yv-cache-info` | `uv-cache-info` | Вычисление отпечатков кэша по `cache-keys`, git-коммитам, mtime и переменным окружения |
| `yv-distribution-filename` | `uv-distribution-filename` | Парсер и валидатор имён `.whl`, `.tar.gz`, `.zip` (PEP 427/625) |
| `yv-git-types` | `uv-git-types` | Типы Git-ссылок (ветки, теги, SHA, ревизии, `GitUrl`) |
| `yv-state` | `uv-state` | Хранение состояния `yv` (`StateStore`) |
| `yv-warnings` | `uv-warnings` | Однократные предупреждения пользователя (`warn_user_once`) |
| `yv-pep508` | `uv-pep508` | Парсер требований PEP 508 и булева алгебра деревьев маркеров окружения (`MarkerTree`) |
| `yv-project-edit` | `uv-project-edit` | Точечное редактирование `pyproject.toml` с сохранением структуры и комментариев |
| `yv-python-types` | `uv-python-types` | Запросы Python (`PythonRequest`), реализации (CPython/PyPy/GraalPy), метаданные сборок |
| `yv-scripts` | `uv-scripts` | Парсинг и запись inline-метаданных скриптов **PEP 723** (`# /// script`) |
| `yv-trampoline-builder` | `uv-trampoline-builder` | Генерация скриптов-обёрток (`entry_points.txt`) и исполняемых трамплинов |
| `yv-virtualenv` | `uv-virtualenv` | Нативное создание виртуальных окружений (`pyvenv.cfg`, симлинки, `activate*`, `_virtualenv.pth`) |
| `yv-sigstore` | `uv-sigstore` | Криптографическая проверка аттестаций **PEP 740**, DSSE, Fulcio, Rekor v1 (OpenSSL) |

### Уровень 3 — Кэш, распаковка, Git, PyPI, аудит (9 крейтов)
| Крейт `yv` | Апстрим `uv` | Назначение |
|---|---|---|
| `yv-cache` | `uv-cache` | Версионированные бакеты кэша (`simple-v18`, `wheels-v5`, `archive-v0`, `osv-v0` и др.), `prune`/`clean` |
| `yv-extract` | `uv-extract` | Потоковая и in-memory распаковка `.whl` (ZIP), `.tar.gz`, `.tar.bz2`, `.tar.xz`, `.tar.zst` (`libarchive`/`zlib`/`zstd`) |
| `yv-command-support` | `uv-command-support` | `Printer`, форматирование длительностей, `ExitStatus` |
| `yv-git` | `uv-git` | Клонирование, fetch, checkout и кэширование Git-репозиториев через `libgit2` |
| `yv-preview` | `uv-preview` | Реестр preview-функций и флагов `--preview` |
| `yv-pypi-types` | `uv-pypi-types` | Модели PEP 503/691 Simple API, `CoreMetadata` (METADATA 2.1–2.4), `PyProjectToml`, `HashDigests` |
| `yv-audit` | `uv-audit` | Клиент OSV API (`libcurl`), парсер CVSS 3.x/4.0, дедупликация алиасов, рендеринг Text/JSON/**SARIF 2.1.0**, PEP 792 |
| `yv-bin-install` | `uv-bin-install` | Загрузка и кэширование управляемых бинарников (например, `ruff`) |
| `yv-test` | `uv-test` | Инфраструктура интеграционного тестирования (mock PyPI/Warehouse, генератор колёс/sdist, временные песочницы) |

### Уровень 4 — Сборка бэкенда, дистрибутивы, инсталлятор wheel, CLI (8 крейтов)
| Крейт `yv` | Апстрим `uv` | Назначение |
|---|---|---|
| `yv-build-backend` | `uv-build-backend` | Нативный высокопроизводительный бэкенд сборки **`uv_build`** (`.whl`, `.tar.gz`, editable `.pth`, `RECORD`, `WHEEL`, `METADATA`) |
| `yv-distribution-types` | `uv-distribution-types` | Унифицированная иерархия `Dist` / `BuiltDist` / `SourceDist` / `CachedDist` / `InstalledDist` / `IndexLocations` |
| `yv-build` | `uv-build` | Вспомогательная логика сборки пакетов |
| `yv-configuration` | `uv-configuration` | Конфигурация `uv.toml` / `[tool.uv]`, индексы, стратегии, constraints, reinstall/upgrade |
| `yv-install-wheel` | `uv-install-wheel` | Распаковка и установка колёс в `site-packages` (hardlink/reflink/copy, `RECORD`, `direct_url.json`, `entry_points.txt`, `.pyc`) |
| `yv-metadata` | `uv-metadata` | Разбор метаданных из wheel, sdist и распакованных каталогов |
| `yv-torch` | `uv-torch` | Автоопределение CUDA/ROCm/XPU и выбор бэкенда индексов PyTorch |
| `yv-cli` | `uv-cli` | Полный разбор всех 23 команд и 8 групп подкоманд (`CLI11`), переменные окружения `UV_*`/`YV_*`, алиас `yvx`/`uvx` |

### Уровень 5 — Lockfile, воркспейсы, HTTP-клиент, инструменты, настройки (12 крейтов)
| Крейт `yv` | Апстрим `uv` | Назначение |
|---|---|---|
| `yv-lock` | `uv-lock` | Модель, TOML-парсер и сериализатор `uv.lock` (v1 rev 3), экспорт в `requirements.txt`, `pylock.toml` (PEP 751), `CycloneDX 1.5` |
| `yv-requirements-txt` | `uv-requirements-txt` | Полный парсер `requirements.txt` (`-r`, `-c`, `-e`, `-i`, `--extra-index-url`, `--hash`, `--no-binary`) |
| `yv-workspace` | `uv-workspace` | Обнаружение проектов, виртуальных и многопакетных воркспейсов, разрешение `[tool.uv.sources]` |
| `yv-python-interpreter` | `uv-python-interpreter` | Опрос интерпретатора Python, `sysconfig`, маркеры окружения, кэш `interpreter-v4` |
| `yv-publish` | `uv-publish` | Multipart-загрузка артефактов на Warehouse/PyPI, проверка дубликатов, Sigstore-бандлы |
| `yv-client` | `uv-client` | `RegistryClient` на `libcurl`: PEP 503 HTML / PEP 691 JSON, PEP 658 sidecar metadata, HTTP Range (чтение METADATA из удалённого ZIP без скачивания всего wheel!), ETag/304 кэш |
| `yv-resolver-types` | `uv-resolver-types` | `Manifest`, `ResolutionGraph`, `Preferences`, `ForkState`, `ResolutionMode` |
| `yv-requirements` | `uv-requirements` | Унифицированная загрузка спецификаций требований из CLI, `pyproject.toml`, `requirements.txt`, скриптов |
| `yv-python-managed` | `uv-python-managed` | Управление загруженными сборками `python-build-standalone` |
| `yv-tool` | `uv-tool` | Реестр установленных CLI-инструментов, манифесты `uv-receipt.toml`, управление `~/.local/bin` |
| `yv-types` | `uv-types` | Общие интерфейсы `BuildContext` / `BuildIsolation` / `HashStrategy` |
| `yv-settings` | `uv-settings` | Слияние настроек из CLI, переменных окружения, `pyproject.toml` и глобального `uv.toml` |

### Уровень 6 — Резолвер, инсталлятор, база дистрибутивов, сборка фронтенда (6 крейтов)
| Крейт `yv` | Апстрим `uv` | Назначение |
|---|---|---|
| `yv-distribution` | `uv-distribution` | `DistributionDatabase`: кэширование, скачивание, проверка хешей, распаковка колёс и сборка sdist |
| `yv-resolver` | `uv-resolver` | Полноценный **CDCL PubGrub**-резолвер с точной 4-случайной алгеброй термов в $V \cup \{\bot\}$, деревом вывода ошибок (`DerivationTree`) и универсальным ветвлением по маркерам окружения (`UniversalResolver`) |
| `yv-installer` | `uv-installer` | `SitePackages`, планировщик диффа (`Plan`: cached/remote/reinstall/uninstall), проверка конфликтов (`Satisfies`), `Installer` |
| `yv-python-discovery` | `uv-python-discovery` | Поиск интерпретаторов по `PATH`, `.python-version`, `VIRTUAL_ENV`, `.venv` и управляемому каталогу |
| `yv-build-frontend` | `uv-build-frontend` | Изолированный фронтенд PEP 517/660 + быстрый путь нативного `uv_build` |
| `yv-python` | `uv-python` | Фасад `PythonManager` и `PythonEnvironment` |

### Уровень 7 — Операционный слой высокого уровня (6 крейтов)
| Крейт `yv` | Апстрим `uv` | Назначение |
|---|---|---|
| `yv-dispatch` | `uv-dispatch` | `BuildDispatch` — центральный оркестратор сборки, разрешения build-зависимостей и доступа к `DistributionDatabase` |
| `yv-audit-operations` | `uv-audit-operations` | Высокоуровневый аудит `uv.lock` и `site-packages` с фильтрацией по группам/extras и `--ignore` |
| `yv-resolve-operations` | `uv-resolve-operations` | Единый пайплайн разрешения зависимостей для `pip`, `lock`, `tool` и `run` |
| `yv-install-operations` | `uv-install-operations` | Пайплайн планирования, загрузки, установки и компиляции байткода |
| `yv-lock-operations` | `uv-lock-operations` | Цикл загрузки, проверки актуальности (`--check`/`--locked`/`--frozen`), обновления и атомарной записи `uv.lock` |
| `yv-environment-operations` | `uv-environment-operations` | Жизненный цикл проектных (`.venv`) и кэшируемых эфемерных окружений (`--with`, `yvx`) |

### Уровень 8 — Командные крейты и финальный бинарник (7 + 1 крейтов)
| Крейт `yv` | Реализуемые команды |
|---|---|
| `yv-project-commands` | `init`, `add`, `remove`, `lock`, `sync`, `run`, `tree`, `export`, `version`, `audit`, `format` |
| `yv-pip-commands` | `pip compile`, `install`, `uninstall`, `sync`, `list`, `freeze`, `show`, `tree`, `check`, `debug` |
| `yv-tool-commands` | `tool run` (`yvx`), `install`, `upgrade`, `list`, `uninstall`, `dir`, `update-shell` |
| `yv-python-commands` | `python list`, `install`, `uninstall`, `upgrade`, `find`, `pin`, `dir`, `update-shell` |
| `yv-build-commands` | `build`, `build-backend` |
| `yv-publish-commands` | `publish` |
| `yv-workspace-commands` | `workspace dir`, `list`, `metadata` |
| `crates/yv` | Точка входа `main()`, диспетчер всех 23 команд, встроенные `venv`, `cache`, `auth`, `self`, `generate-shell-completion`, `help` |

---

## Ключевые архитектурные решения

1. **Математическая точность PubGrub CDCL (`yv-resolver`)**:
   - Каждый терм моделируется в расширенной вселенной версий $V \cup \{\bot\}$, где $\bot$ обозначает «пакет не выбран»: `Positive(R)` требует выбора версии из $R$, `Negative(R)` допускает $(\mathcal{V} \setminus R) \cup \{\bot\}$, `Term::any() = Negative(∅)`, а `Negative(V) = {⊥}` не пуст. Это гарантирует единообразное и безошибочное разрешение как ограниченных диапазонов, так и bare-зависимостей без спецификатора версий.
   - При неразрешимом конфликте строится полное дерево вывода (`DerivationTree`) с человекочитаемым объяснением цепочки несовместимостей.
   - Универсальный режим (`UniversalResolver`) автоматически разбивает пространство маркеров PEP 508 на непересекающиеся ветви (например, `sys_platform == 'win32'` vs `sys_platform == 'linux'`) и сводит их в единый кроссплатформенный `uv.lock`.

2. **Двусторонняя совместимость `uv.lock` (v1, revision 3)**:
   - Структура таблиц `[[package]]`, `[package.source]`, `wheels`, `sdist`, `dependencies`, `resolution-markers`, `requires-dist`, `[[manifest.members]]` полностью соответствует схеме `astral-sh/uv 0.14.0`, что подтверждается сквозным тестом T08 в обе стороны (`uv lock -> yv sync/tree/export` и `yv lock -> uv tree/export`).

3. **Zero-shellout исполнение и производительность**:
   - HTTP/TLS: `libcurl` + OpenSSL с поддержкой HTTP Range-запросов (извлечение `METADATA` из центрального каталога удалённого `.whl` без скачивания архива целиком) и PEP 658 sidecar metadata.
   - Архивы: прямая работа через `libarchive`, `zlib`, `libzstd`, `libbz2`, `liblzma`.
   - Git: `libgit2` с локальным кэшированием bare-зеркал.
   - Запуск подпроцессов (интерпретатор Python, PEP 517 бэкенды, пользовательские команды `yv run` / `yvx`): исключительно безопасный `fork()`/`execvp()` в `yv-unix` без передачи командной строки в `/bin/sh`.

4. **Кросс-компиляторная переносимость и CI**:
   - Кодовая база собирается и проходит все **47 целей CTest** под обоими ведущими компиляторами C++20 — **GCC** и **Clang (lld)** — в GitHub Actions, а на GCC-сборке дополнительно запускается полный **14-ступенчатый E2E-набор** с проверкой дифференциального паритета против оригинального `uv 0.14.0`.
