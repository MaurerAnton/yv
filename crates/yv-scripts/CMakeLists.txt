add_library(yv_scripts STATIC src/scripts.cpp)
target_include_directories(yv_scripts PUBLIC include)
set_target_properties(yv_scripts PROPERTIES CXX_STANDARD 20)
