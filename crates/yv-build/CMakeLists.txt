add_library(yv_build STATIC src/build.cpp)
target_include_directories(yv_build PUBLIC include)
set_target_properties(yv_build PROPERTIES CXX_STANDARD 20)
