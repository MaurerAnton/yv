add_library(yv_platform STATIC
    src/platform.cpp
)
target_include_directories(yv_platform PUBLIC include)
target_link_libraries(yv_platform PUBLIC yv_platform_tags)
set_target_properties(yv_platform PROPERTIES CXX_STANDARD 20)
