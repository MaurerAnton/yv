add_library(yv_pep508 STATIC
    src/pep508.cpp
    src/marker_algebra.cpp
)
target_include_directories(yv_pep508 PUBLIC include)
target_link_libraries(yv_pep508 PUBLIC yv_pep440 yv_normalize yv_small_str yv_fs)
set_target_properties(yv_pep508 PROPERTIES CXX_STANDARD 20)
