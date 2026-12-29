add_library(yv_once_map STATIC
    src/once_map.cpp
)
target_include_directories(yv_once_map PUBLIC include)
target_compile_features(yv_once_map PUBLIC cxx_std_20)
