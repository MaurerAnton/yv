add_library(yv_scripts STATIC
    src/pep723.cpp
    src/scripts.cpp
)
target_include_directories(yv_scripts PUBLIC include)
target_link_libraries(yv_scripts PUBLIC
    yv_fs
    yv_normalize
    yv_pep440
    toml11::toml11
)
set_target_properties(yv_scripts PROPERTIES CXX_STANDARD 20)
target_compile_features(yv_scripts PUBLIC cxx_std_20)
