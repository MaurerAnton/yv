add_library(yv_types STATIC src/types.cpp)
target_include_directories(yv_types PUBLIC include)
set_target_properties(yv_types PROPERTIES CXX_STANDARD 20)
