add_library(yv_settings STATIC src/settings.cpp)
target_include_directories(yv_settings PUBLIC include)
set_target_properties(yv_settings PROPERTIES CXX_STANDARD 20)
