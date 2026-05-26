add_library(yv_extract STATIC src/extract.cpp)
target_include_directories(yv_extract PUBLIC include)
set_target_properties(yv_extract PROPERTIES CXX_STANDARD 20)
