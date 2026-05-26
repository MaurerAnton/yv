add_library(yv_distribution STATIC
    src/distribution.cpp
)
target_include_directories(yv_distribution PUBLIC include)
target_link_libraries(yv_distribution PUBLIC yv_distribution_types yv_pep440)
set_target_properties(yv_distribution PROPERTIES CXX_STANDARD 20)
