add_library(yv_install_wheel STATIC
    src/record.cpp
    src/script.cpp
    src/linker.cpp
    src/wheel.cpp
    src/uninstall.cpp
    src/install_wheel.cpp
)
target_include_directories(yv_install_wheel PUBLIC include)
target_link_libraries(yv_install_wheel PUBLIC
    yv_distribution_filename
    yv_distribution_types
    yv_extract
    yv_flags
    yv_fs
    yv_normalize
    yv_pep440
    yv_preview
    yv_pypi_types
    yv_shell
    yv_trampoline_builder
    yv_unix
    yv_warnings
    ZLIB::ZLIB
    OpenSSL::Crypto
)
set_target_properties(yv_install_wheel PROPERTIES CXX_STANDARD 20)
