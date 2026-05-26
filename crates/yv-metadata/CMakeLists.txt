add_library(yv_metadata STATIC src/metadata.cpp)
target_include_directories(yv_metadata PUBLIC include)
set_target_properties(yv_metadata PROPERTIES CXX_STANDARD 20)
