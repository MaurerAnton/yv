#pragma once

// yv-build-frontend: зонтичный заголовок порта uv-build-frontend 0.14.0 (C++20).
// Полный PEP 517 / PEP 518 / PEP 660 фронтенд сборки с нативным C++ быстрым путём
// для `uv_build` / `yv_build` и изолированной поддержкой произвольных бэкендов.
// Пространство имён: yv::build_frontend

#include "yv/build_frontend/config.hpp"
#include "yv/build_frontend/source_build.hpp"

namespace yv::build_frontend {

// Все основные типы доступны через #include "yv/build_frontend.hpp":
//   - BuildBackendConfig (config.hpp)
//   - BuildFrontendError, BuildFrontendErrorKind, BuildFrontendOptions, BuildArtifact (config.hpp)
//   - SourceBuild, InstallBuildRequiresFn, InstallBuildRequiresInput (source_build.hpp)
//   - is_native_backend_name, build_pep517_runner_script (source_build.hpp)

} // namespace yv::build_frontend
