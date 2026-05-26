add_library(yv_client STATIC
    src/client.cpp
)
target_include_directories(yv_client PUBLIC include)
target_link_libraries(yv_client PUBLIC yv_distribution_types yv_pep440 CURL::libcurl)
set_target_properties(yv_client PROPERTIES CXX_STANDARD 20)
