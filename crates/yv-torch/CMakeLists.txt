add_library(yv_torch STATIC src/torch.cpp)
target_include_directories(yv_torch PUBLIC include)
set_target_properties(yv_torch PROPERTIES CXX_STANDARD 20)
