add_library(yv_audit STATIC
    src/types.cpp
    src/cvss.cpp
    src/osv.cpp
    src/report.cpp
    src/audit.cpp
)

target_include_directories(yv_audit PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_compile_features(yv_audit PUBLIC cxx_std_20)

set_target_properties(yv_audit PROPERTIES CXX_STANDARD 20)

target_link_libraries(yv_audit PUBLIC
    yv_cache
    yv_normalize
    yv_pep440
    yv_redacted
    CURL::libcurl
    nlohmann_json::nlohmann_json
)
