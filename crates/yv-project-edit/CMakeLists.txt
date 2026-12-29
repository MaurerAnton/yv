add_library(yv_project_edit STATIC
    src/toml_span.cpp
    src/project_edit.cpp
)
target_include_directories(yv_project_edit PUBLIC include)
target_link_libraries(yv_project_edit PUBLIC
    yv_fs
    yv_normalize
    yv_pep440
    toml11::toml11
)
set_target_properties(yv_project_edit PROPERTIES CXX_STANDARD 20)
target_compile_features(yv_project_edit PUBLIC cxx_std_20)
