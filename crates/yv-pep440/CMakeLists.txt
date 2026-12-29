add_library(yv_pep440 STATIC
    src/pep440.cpp
    src/version_ranges.cpp
)
target_include_directories(yv_pep440 PUBLIC include)
target_link_libraries(yv_pep440 PUBLIC yv_small_str)
set_target_properties(yv_pep440 PROPERTIES CXX_STANDARD 20)
