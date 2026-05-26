add_library(yv_test STATIC src/test_util.cpp)
target_include_directories(yv_test PUBLIC include)
set_target_properties(yv_test PROPERTIES CXX_STANDARD 20)
