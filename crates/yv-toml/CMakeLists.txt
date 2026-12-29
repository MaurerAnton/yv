add_library(yv_toml STATIC
    src/toml.cpp
)
target_include_directories(yv_toml PUBLIC include)
target_link_libraries(yv_toml PUBLIC toml11::toml11)
target_compile_features(yv_toml PUBLIC cxx_std_20)
