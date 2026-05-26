add_library(yv_pypi_types STATIC src/pypi_types.cpp)
target_include_directories(yv_pypi_types PUBLIC include)
target_link_libraries(yv_pypi_types PUBLIC yv_pep440)
set_target_properties(yv_pypi_types PROPERTIES CXX_STANDARD 20)
