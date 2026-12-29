add_library(yv_flags STATIC
    src/flags.cpp
)
target_include_directories(yv_flags PUBLIC include)
target_compile_features(yv_flags PUBLIC cxx_std_20)
