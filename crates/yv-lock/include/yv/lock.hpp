#pragma once

// yv-lock: зонтичный заголовок порта uv-lock 0.14.0.
// Пространство имён: yv::lock
//
// Модульные заголовки:
//   - yv/lock/model.hpp      (Source, Wheel, Sdist, Dependency, PackageMetadata, Package, Manifest, LockOptions, Lock)
//   - yv/lock/toml_codec.hpp (parse_lock_toml, serialize_lock_toml, read_lock_file, write_lock_file_atomic)
//   - yv/lock/operations.hpp (Lock::to_resolution, Lock::satisfies, Lock::preferences, поиск пакетов)
//   - yv/lock/export.hpp     (requirements.txt, PEP 751 pylock.toml, CycloneDX 1.5 SBOM)
//   - yv/lock/tree.hpp       (render_tree / uv tree)

#include "yv/lock/model.hpp"
#include "yv/lock/toml_codec.hpp"
#include "yv/lock/operations.hpp"
#include "yv/lock/export.hpp"
#include "yv/lock/tree.hpp"
