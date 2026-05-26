add_library(yv_globfilter STATIC src/globfilter.cpp)
target_include_directories(yv_globfilter PUBLIC include)
set_target_properties(yv_globfilter PROPERTIES CXX_STANDARD 20)
