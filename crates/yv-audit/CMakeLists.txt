add_library(yv_audit STATIC src/audit.cpp)
target_include_directories(yv_audit PUBLIC include)
set_target_properties(yv_audit PROPERTIES CXX_STANDARD 20)
