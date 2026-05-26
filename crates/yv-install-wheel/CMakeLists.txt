add_library(yv_install_wheel STATIC
    src/install_wheel.cpp
)
target_include_directories(yv_install_wheel PUBLIC include)
target_link_libraries(yv_install_wheel PUBLIC yv_distribution_types z)
set_target_properties(yv_install_wheel PROPERTIES CXX_STANDARD 20)
