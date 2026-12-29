add_library(yv_virtualenv STATIC
    src/activator_templates.cpp
    src/virtualenv.cpp
)
target_include_directories(yv_virtualenv PUBLIC include)
target_compile_features(yv_virtualenv PUBLIC cxx_std_20)
target_link_libraries(yv_virtualenv PUBLIC
    yv_console
    yv_errors
    yv_fs
    yv_platform_tags
    yv_shell
    yv_unix
    yv_version
)
