# yv — полноценный порт Astral `uv` v0.14.0 на C++20

**`yv`** — быстрый, нативный пакетный и проектный менеджер для Python на современном **ISO C++20**, спроектированный с сохранением модульной архитектуры, алгоритмов, форматов файлов и CLI-интерфейса оригинального [astral-sh/uv](https://github.com/astral-sh/uv) (версия `0.14.0`).

Реализация не содержит заглушек (`0` stubs, `0` `TODO`/`FIXME`/`UNIMPLEMENTED`) и внешних обёрток через `std::system()` / `popen()` (`0` shellouts): весь стек — от парсера PEP 440/508 и универсального CDCL PubGrub-резолвера до HTTP-клиента (PEP 503/691/658/Range), нативного бэкенда сборки `uv_build`, хардлинк-инсталлятора, двусторонне совместимого `uv.lock`, OSV-аудита и Sigstore PEP 740 — написан напрямую на C++20.

---

## Ключевые показатели кодовой базы

| Метрика | Значение |
|---|---|
| Целевая версия апстрима | `astral-sh/uv` **0.14.0** |
| Стандарт языка | ISO **C++20** (GCC & Clang, Ninja/CMake) |
| Модульная структура | **91 крейт** (9 топологических уровней DAG + бинарник `yv`) |
| Исходный код (`crates/`) | **419 файлов**, **121 089 строк** C++20 |
| Тестовая база (`tests/`) | **48 файлов**, **~19 960 строк** (47 целей CTest + E2E/дифференциальный набор) |
| Всего в репозитории | **467 файлов**, **~141 050 строк** |
| Заглушки / `TODO` / `FIXME` / `std::system` | **0** |
| Модульные и интеграционные тесты (`CTest`) | **47 / 47** (GCC и Clang) |
| Сквозные тесты + паритет с `uv 0.14.0` (`run_e2e.py`) | **12/12 шагов (сценарии T01–T14)**, включая двустороннюю совместимость `uv.lock` (`uv ⇄ yv`) |

---

## Поддерживаемые возможности и команды CLI

Бинарник `yv` (а также его симлинк-алиас **`yvx`**, эквивалентный `uvx` -> `yv tool run`) реализует все **23 команды верхнего уровня** и **8 групп подкоманд** апстрима `uv 0.14.0`:

### Проекты, рабочие пространства и скрипты PEP 723
- `yv init` — инициализация приложений (`--app`), библиотек (`--lib`, с нативным `uv_build`), пакетов (`--package`), виртуальных воркспейсов (`--bare`) и одиночных скриптов PEP 723 (`--script`).
- `yv add` / `yv remove` — редактирование `pyproject.toml` (или PEP 723 блока скрипта с сохранением форматирования), обновление `uv.lock` и синхронизация `.venv`.
- `yv lock` — универсальное кроссплатформенное разрешение зависимостей (PubGrub CDCL + форки по маркерам окружения) и запись `uv.lock` (`version = 1`, `revision = 3`), **двусторонне совместимого с оригинальным `uv 0.14.0`**. Поддерживаются `--check`, `--upgrade`, `--upgrade-package`, `--locked`, `--frozen`, `--resolution highest|lowest|lowest-direct`.
- `yv sync` — точная синхронизация `.venv` из `uv.lock` с жёсткими ссылками / copy-on-write (`reflink`) и опциональной компиляцией `.pyc`.
- `yv run` — запуск команд, модулей и PEP 723 скриптов в проектном или эфемерном окружении (`--with`, `--with-requirements`, `--no-project`, `--env-file`).
- `yv tree` — визуализация графа зависимостей (`--depth`, `--invert`, `--outdated`, `--frozen`).
- `yv export` — экспорт `uv.lock` в форматы `requirements-txt` (с хешами SHA-256), `pylock` (PEP 751 `pylock.toml`) и `cyclonedx1.5` (SBOM JSON).
- `yv version` — чтение и инкремент версии проекта (`--bump major|minor|patch|alpha|beta|rc|post|dev|stable`, `--short`, `--output-format json`).
- `yv audit` — аудит уязвимостей зависимостей через OSV API (`/v1/querybatch` + `/v1/vulns/{id}`), форматы отчётов `text`, `json`, **SARIF 2.1.0**, поддержка `--ignore-vulnerability`, `--ignore-unfixed`, `--service-url`, PEP 792 adverse statuses.
- `yv format` — форматирование Python-кода через управляемый `ruff`.
- `yv workspace dir | list | metadata` — инспекция монорепозиториев и графа участников воркспейса.

### Сборка и публикация пакетов
- `yv build` — сборка source distributions (`.tar.gz`) и колёс (`.whl`) с помощью встроенного нативного бэкенда **`uv_build`** (быстрый путь без запуска Python) или произвольного PEP 517/660 бэкенда в изолированном окружении (`yv-build-frontend`).
- `yv build-backend` — реализация хуков PEP 517/660 (`build-sdist`, `build-wheel`, `build-editable`, `get-requires-*`, `prepare-metadata-*`).
- `yv publish` — загрузка артефактов (`.whl`, `.tar.gz`) на PyPI/Warehouse (`/legacy/` multipart upload), поддержка `--token`, `--username`/`--password`, keyring, `.netrc`, Sigstore PEP 740 attestations и `--check-url`.

### Совместимый интерфейс `pip` и виртуальные окружения
- `yv venv` — сверхбыстрое создание виртуальных окружений (`pyvenv.cfg`, `activate` для bash/fish/csh/nu/ps1/bat, `--seed`, `--relocatable`, `--system-site-packages`, `--prompt`).
- `yv pip compile` — разрешение `requirements.in` / `pyproject.toml` с опциями `--generate-hashes`, `--universal`, `--python-version`, `--python-platform`, `--override`, `--constraint`.
- `yv pip install | uninstall | sync | list | freeze | show | tree | check | debug` — полный цикл управления `site-packages` и проверки целостности окружения.

### Инструменты, интерпретаторы Python, кэш и аутентификация
- `yv tool run | install | upgrade | list | uninstall | dir | update-shell` (+ алиас **`yvx`**) — изолированная установка и запуск CLI-инструментов с разбором `entry_points.txt`, генерацией обёрток/трамплинов и манифестов `uv-receipt.toml`.
- `yv python list | install | uninstall | upgrade | find | pin | dir | update-shell` — обнаружение системных и управляемых интерпретаторов (с кэшированием метаданных и загрузкой `python-build-standalone`).
- `yv cache dir | size | prune | clean` — управление многоуровневым глобальным кэшем (`simple-v18`, `wheels-v5`, `archive-v0`, `sdists-v9`, `git-v0`, `osv-v0`, `interpreter-v4`).
- `yv auth login | logout | token | dir` — управление учётными данными индексов и приватных реестров (TOML-хранилище, `.netrc`, системный keyring, HTTP Basic/Bearer, PyTorch/GCS/GCP).
- `yv self version | update` и `yv generate-shell-completion bash|zsh|fish|powershell|elvish`.

---

## Зависимости и сборка

### Системные зависимости (Linux / Ubuntu 24.04)

```bash
sudo apt-get update && sudo apt-get install -y \
  cmake ninja-build g++ pkg-config \
  libcurl4-openssl-dev libssl-dev \
  zlib1g-dev libzstd-dev libbz2-dev liblzma-dev \
  libarchive-dev libgit2-dev python3 python3-venv
```

Внешние header-only / CMake-библиотеки подтягиваются автоматически через `FetchContent` (`nlohmann/json v3.11.3`, `CLI11 v2.4.2`, `spdlog v1.15.2`, `toml11 v4.4.0`, `cpp-httplib v0.18.5`).

### Сборка с GCC или Clang (C++20)

```bash
# Сборка с GCC (по умолчанию)
cmake -S . -B build -G Ninja \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DCMAKE_CXX_STANDARD=20
cmake --build build -j$(nproc)

# Сборка с Clang + lld
CC=clang CXX=clang++ cmake -S . -B build-clang -G Ninja \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DCMAKE_CXX_STANDARD=20 \
  -DCMAKE_EXE_LINKER_FLAGS="-fuse-ld=lld"
cmake --build build-clang -j$(nproc)
```

Итоговый исполняемый файл создаётся по пути `build/bin/yv`.

---

## Тестирование и проверка паритета

### 1. Модульные и интеграционные тесты (47 целей CTest)

```bash
ctest --test-dir build --output-on-failure -j$(nproc)
```

Набор покрывает все 9 уровней крейтов: PEP 440/508 и алгебру диапазонов версий, PubGrub CDCL и универсальные форки, `uv.lock` парсер/сериализатор и экспорт, HTTP-клиент против встроенного mock-сервера, нативную сборку `uv_build` и PEP 517, распаковку и установку wheel, виртуальные окружения, OSV/SARIF аудит, Sigstore/Rekor, CLI-парсер, операционный слой и интеграцию всех командных крейтов.

### 2. Сквозной E2E-набор и дифференциальный паритет с апстримом `uv 0.14.0`

```bash
python3 tests/e2e/run_e2e.py --yv-bin build/bin/yv --uv-bin "$(which uv)"
```

Скрипт [tests/e2e/run_e2e.py](tests/e2e/run_e2e.py) поднимает локальный многопоточный HTTP-сервер (PEP 503/691 Simple API + PEP 658 sidecar `.metadata` + HTTP Range + Warehouse `/legacy/` + OSV `/v1/querybatch` и `/v1/vulns/{id}`) и прогоняет **12 комплексных E2E-шагов (сценарии T01–T14)**, включая:
- прямое дифференциальное сравнение `yv` и установленного оригинального `uv 0.14.0` на `venv` и `pip compile`;
- **двустороннюю совместимость `uv.lock`**: файл, созданный `uv lock`, читается и синхронизируется в `yv tree/export/sync --frozen` с живым импортом в Python; файл, созданный `yv lock`, читается без ошибок оригинальным `uv tree/export --frozen`;
- реальный запуск собранных пакетов, PEP 723 скриптов, CLI-инструментов (`yv tool install` и симлинк `yvx`), монорепозиториев (`yv workspace`), кэша/авторизации и OSV-аудита (Text/JSON/SARIF).

---

## Архитектура

Подробная карта всех **91 крейтов**, граф зависимостей DAG по 9 уровням и описание внутренних подсистем приведены в файле [ARCHITECTURE.md](ARCHITECTURE.md).
