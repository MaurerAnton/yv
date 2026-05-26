add_library(yv_errors STATIC
    src/errors.cpp
)
target_include_directories(yv_errors PUBLIC include)
target_link_libraries(yv_errors PUBLIC spdlog::spdlog)
