add_library(yv_bin_install STATIC src/bin-install.cpp)
target_include_directories(yv_bin_install PUBLIC include)
set_target_properties(yv_bin_install PROPERTIES CXX_STANDARD 20)
