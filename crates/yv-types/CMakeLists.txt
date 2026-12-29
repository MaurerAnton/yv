add_library(yv_types STATIC src/types.cpp)
target_include_directories(yv_types PUBLIC include)
target_link_libraries(yv_types PUBLIC
    yv_cache
    yv_configuration
    yv_distribution_filename
    yv_distribution_types
    yv_errors
    yv_git
    yv_normalize
    yv_once_map
    yv_pep440
    yv_pypi_types
    yv_python_interpreter
    yv_redacted
)
set_target_properties(yv_types PROPERTIES CXX_STANDARD 20)
