add_library(yv_requirements STATIC
    src/sources.cpp
    src/specification.cpp
)
target_include_directories(yv_requirements PUBLIC include)
target_link_libraries(yv_requirements PUBLIC
    yv_configuration
    yv_distribution_types
    yv_requirements_txt
    yv_scripts
    yv_workspace
    toml11::toml11
)
set_target_properties(yv_requirements PROPERTIES CXX_STANDARD 20)
target_compile_features(yv_requirements PUBLIC cxx_std_20)
