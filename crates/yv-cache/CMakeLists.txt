add_library(yv_cache STATIC
    src/cache.cpp
    src/removal.cpp
)
target_include_directories(yv_cache PUBLIC include)
set_target_properties(yv_cache PROPERTIES CXX_STANDARD 20)
target_compile_features(yv_cache PUBLIC cxx_std_20)
target_link_libraries(yv_cache PUBLIC
    yv_cache_key
    yv_cache_info
    yv_dirs
    yv_errors
    yv_fastid
    yv_fs
    yv_redacted
    yv_static
)
