add_library(yv_version STATIC
    src/version.cpp
)
target_include_directories(yv_version PUBLIC include)
target_link_libraries(yv_version PUBLIC spdlog::spdlog)
