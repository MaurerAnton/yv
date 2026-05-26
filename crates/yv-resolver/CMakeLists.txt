add_library(yv_resolver STATIC
    src/resolver/error.cpp
    src/resolver/manifest.cpp
    src/resolver/pubgrub.cpp
    src/resolver/version_map.cpp
    src/resolver/resolver.cpp
    src/resolver/lock.cpp
    src/resolver/dependency_provider.cpp
    src/resolver/candidate_selector.cpp
    src/resolver/resolution.cpp
)
target_include_directories(yv_resolver PUBLIC include)
target_link_libraries(yv_resolver PUBLIC
    nlohmann_json::nlohmann_json
    spdlog::spdlog
    yv_pep440
    yv_pep508
    yv_small_str
    yv_fastid
)
set_target_properties(yv_resolver PROPERTIES CXX_STANDARD 20)
