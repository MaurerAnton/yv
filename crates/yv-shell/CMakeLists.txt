add_library(yv_shell STATIC src/shell.cpp)
target_include_directories(yv_shell PUBLIC include)
set_target_properties(yv_shell PROPERTIES CXX_STANDARD 20)
