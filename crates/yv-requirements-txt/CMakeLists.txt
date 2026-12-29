add_library(yv_requirements_txt STATIC
    src/shquote.cpp
    src/requirement.cpp
    src/parser.cpp
)
target_include_directories(yv_requirements_txt PUBLIC include)
target_link_libraries(yv_requirements_txt PUBLIC
    yv_configuration
    yv_distribution_types
    yv_errors
    yv_fs
    yv_git_types
    yv_normalize
    yv_pep508
    yv_pypi_types
    yv_redacted
    yv_warnings
    CURL::libcurl
)
set_target_properties(yv_requirements_txt PROPERTIES CXX_STANDARD 20)
target_compile_features(yv_requirements_txt PUBLIC cxx_std_20)
