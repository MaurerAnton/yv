add_library(yv_bin_install STATIC src/bin_install.cpp)
target_include_directories(yv_bin_install PUBLIC include)
target_compile_features(yv_bin_install PUBLIC cxx_std_20)
target_link_libraries(yv_bin_install PUBLIC
    yv_cache
    yv_distribution_filename
    yv_extract
    yv_fs
    yv_platform
    yv_redacted
    yv_static
    yv_version
    CURL::libcurl
)
