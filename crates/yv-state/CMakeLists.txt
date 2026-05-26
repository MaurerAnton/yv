add_library(yv_state STATIC src/state.cpp)
target_include_directories(yv_state PUBLIC include)
set_target_properties(yv_state PROPERTIES CXX_STANDARD 20)
