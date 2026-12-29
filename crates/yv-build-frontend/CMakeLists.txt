# yv-build-frontend: полный PEP 517 / PEP 518 / PEP 660 фронтенд сборки (порт uv-build-frontend 0.14.0)

add_library(yv_build_frontend STATIC
    src/config.cpp
    src/pep517_runner.cpp
    src/source_build.cpp
    src/source_build_hooks.cpp
)

target_include_directories(yv_build_frontend PUBLIC include)

target_link_libraries(yv_build_frontend
    PUBLIC
        yv_auth
        yv_build_backend
        yv_cache
        yv_cache_key
        yv_configuration
        yv_distribution
        yv_distribution_types
        yv_errors
        yv_fs
        yv_normalize
        yv_pep440
        yv_pep508
        yv_preview
        yv_pypi_types
        yv_python_interpreter
        yv_static
        yv_unix
        yv_virtualenv
        yv_warnings
        toml11::toml11
        nlohmann_json::nlohmann_json
)

target_compile_features(yv_build_frontend PUBLIC cxx_std_20)
set_target_properties(yv_build_frontend PROPERTIES CXX_STANDARD 20)
