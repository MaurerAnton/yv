add_library(yv_metadata STATIC
    src/archive_reader.cpp
    src/metadata.cpp
)
target_include_directories(yv_metadata PUBLIC include)
target_link_libraries(yv_metadata PUBLIC
    yv_distribution_filename
    yv_distribution_types
    yv_extract
    yv_normalize
    yv_pep440
    yv_pypi_types
)
set_target_properties(yv_metadata PROPERTIES CXX_STANDARD 20)
