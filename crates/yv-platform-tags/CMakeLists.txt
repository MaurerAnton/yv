add_library(yv_platform_tags STATIC
    src/platform_tags.cpp
    src/tags.cpp
)
target_include_directories(yv_platform_tags PUBLIC include)
set_target_properties(yv_platform_tags PROPERTIES CXX_STANDARD 20)
