add_library(yv_git_types STATIC src/git_types.cpp)
target_include_directories(yv_git_types PUBLIC include)
set_target_properties(yv_git_types PROPERTIES CXX_STANDARD 20)
