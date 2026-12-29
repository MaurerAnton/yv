add_library(yv_small_str STATIC
    src/small_string.cpp
)
target_include_directories(yv_small_str PUBLIC include)
target_compile_features(yv_small_str PUBLIC cxx_std_20)
