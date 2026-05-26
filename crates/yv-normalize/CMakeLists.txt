add_library(yv_normalize STATIC src/normalize.cpp)
target_include_directories(yv_normalize PUBLIC include)
set_target_properties(yv_normalize PROPERTIES CXX_STANDARD 20)
