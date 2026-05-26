add_library(yv_preview STATIC src/preview.cpp)
target_include_directories(yv_preview PUBLIC include)
set_target_properties(yv_preview PROPERTIES CXX_STANDARD 20)
