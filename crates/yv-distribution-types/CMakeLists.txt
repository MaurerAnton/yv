add_library(yv_distribution_types STATIC
    src/distribution_types.cpp
)
target_include_directories(yv_distribution_types PUBLIC include)
target_link_libraries(yv_distribution_types PUBLIC yv_pep440 yv_pep508 yv_small_str yv_fastid yv_redacted)
set_target_properties(yv_distribution_types PROPERTIES CXX_STANDARD 20)
