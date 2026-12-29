add_library(yv_extract STATIC
    src/hash.cpp
    src/dirhash.cpp
    src/archive_path.cpp
    src/archive.cpp
)
target_include_directories(yv_extract PUBLIC include)
set_target_properties(yv_extract PROPERTIES CXX_STANDARD 20)
target_compile_features(yv_extract PUBLIC cxx_std_20)
target_link_libraries(yv_extract PUBLIC
    yv_fs
    yv_distribution_filename
    yv_static
    yv_threads
    ZLIB::ZLIB
    OpenSSL::Crypto
)
if(TARGET PkgConfig::LIBARCHIVE)
    target_link_libraries(yv_extract PUBLIC PkgConfig::LIBARCHIVE)
    target_compile_definitions(yv_extract PRIVATE YV_HAS_LIBARCHIVE=1)
endif()
