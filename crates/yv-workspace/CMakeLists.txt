add_library(yv_workspace STATIC
    src/workspace.cpp
)
target_include_directories(yv_workspace PUBLIC include)
target_link_libraries(yv_workspace PUBLIC yv_pep440 yv_pep508 yv_distribution_types)
set_target_properties(yv_workspace PROPERTIES CXX_STANDARD 20)
