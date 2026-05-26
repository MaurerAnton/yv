add_library(yv_python STATIC
    src/python.cpp
)
target_include_directories(yv_python PUBLIC include)
target_link_libraries(yv_python PUBLIC yv_pep440)
set_target_properties(yv_python PROPERTIES CXX_STANDARD 20)
