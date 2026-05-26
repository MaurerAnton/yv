add_library(yv_git STATIC src/git.cpp)
target_include_directories(yv_git PUBLIC include)
target_link_libraries(yv_git PUBLIC yv_git_types)
set_target_properties(yv_git PROPERTIES CXX_STANDARD 20)
