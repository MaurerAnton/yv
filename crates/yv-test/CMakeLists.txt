add_library(yv_test STATIC
    src/test_util.cpp
    src/wheel_builder.cpp
    src/sdist_builder.cpp
    src/mock_pypi.cpp
)
target_include_directories(yv_test PUBLIC include)
target_compile_features(yv_test PUBLIC cxx_std_20)
set_target_properties(yv_test PROPERTIES CXX_STANDARD 20)
target_link_libraries(yv_test PUBLIC
    yv_fs
    yv_unix
    yv_extract
    ZLIB::ZLIB
    OpenSSL::Crypto
    httplib::httplib
    nlohmann_json::nlohmann_json
    Threads::Threads
)
