add_library(yv_cli STATIC
    src/types.cpp
    src/parse_global.cpp
    src/parse_project.cpp
    src/parse_pip_tool.cpp
    src/parse_python_misc.cpp
    src/completions.cpp
)

target_sources(yv_cli PRIVATE
    src/parse_internal.hpp
    src/parse_helpers.hpp
)

target_include_directories(yv_cli PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_compile_features(yv_cli PUBLIC cxx_std_20)

target_link_libraries(yv_cli PUBLIC
    CLI11::CLI11
    yv_configuration
    yv_normalize
    yv_pep440
    yv_pep508
    yv_preview
    yv_python_types
    yv_redacted
    yv_shell
    yv_static
    yv_version
)
