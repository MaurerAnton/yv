add_library(yv_build STATIC src/build.cpp)
target_include_directories(yv_build PUBLIC include)
target_compile_features(yv_build PUBLIC cxx_std_20)
target_link_libraries(yv_build PUBLIC
    yv_build_backend
    yv_logging
    yv_preview
    yv_static
    yv_version
)
set_target_properties(yv_build PROPERTIES CXX_STANDARD 20)
