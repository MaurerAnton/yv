add_library(yv_trampoline STATIC src/trampoline.cpp)
target_include_directories(yv_trampoline PUBLIC include)
set_target_properties(yv_trampoline PROPERTIES CXX_STANDARD 20)
