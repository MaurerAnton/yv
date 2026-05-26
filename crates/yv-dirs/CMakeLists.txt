add_library(yv_dirs STATIC src/dirs.cpp)
target_include_directories(yv_dirs PUBLIC include)
set_target_properties(yv_dirs PROPERTIES CXX_STANDARD 20)
