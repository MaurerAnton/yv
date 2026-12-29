add_library(yv_workspace STATIC
    src/dependency_groups.cpp
    src/package_member.cpp
    src/project.cpp
    src/pyproject.cpp
    src/pyproject_project.cpp
    src/source_parse.cpp
    src/sources.cpp
    src/workspace.cpp
    src/workspace_discovery.cpp
)

target_include_directories(yv_workspace PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features(yv_workspace PUBLIC cxx_std_20)
set_target_properties(yv_workspace PROPERTIES CXX_STANDARD 20)

target_link_libraries(yv_workspace PUBLIC
    yv_build_backend
    yv_cache
    yv_configuration
    yv_distribution_types
    yv_errors
    yv_fs
    yv_macros
    yv_normalize
    yv_once_map
    yv_options_metadata
    yv_pep440
    yv_pep508
    yv_pypi_types
    yv_redacted
    yv_static
    yv_toml
    yv_warnings
    toml11::toml11
    nlohmann_json::nlohmann_json
)
