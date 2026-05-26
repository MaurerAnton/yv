add_library(yv_tool STATIC src/tool.cpp)
target_include_directories(yv_tool PUBLIC include)
target_link_libraries(yv_tool PUBLIC yv_virtualenv)
set_target_properties(yv_tool PROPERTIES CXX_STANDARD 20)
