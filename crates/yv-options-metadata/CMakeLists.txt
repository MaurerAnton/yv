add_library(yv_options_metadata STATIC
    src/options_metadata.cpp
)
target_include_directories(yv_options_metadata PUBLIC include)
target_compile_features(yv_options_metadata PUBLIC cxx_std_20)
