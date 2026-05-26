# YV Integration Tests

add_executable(test_pep440 test_pep440.cpp)
target_link_libraries(test_pep440 PRIVATE yv_pep440)
set_target_properties(test_pep440 PROPERTIES CXX_STANDARD 20 RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/tests)
add_test(NAME pep440 COMMAND test_pep440)

add_executable(test_pep440_comprehensive test_pep440_comprehensive.cpp)
target_link_libraries(test_pep440_comprehensive PRIVATE yv_pep440)
set_target_properties(test_pep440_comprehensive PROPERTIES CXX_STANDARD 20 RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/tests)
add_test(NAME pep440_comprehensive COMMAND test_pep440_comprehensive)

add_executable(test_pep508 test_pep508.cpp)
target_link_libraries(test_pep508 PRIVATE yv_pep508 yv_pep440 yv_small_str)
set_target_properties(test_pep508 PROPERTIES CXX_STANDARD 20 RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/tests)
add_test(NAME pep508 COMMAND test_pep508)

# add_executable(test_pep508_comprehensive test_pep508_comprehensive.cpp)
# target_link_libraries(test_pep508_comprehensive PRIVATE yv_pep508 yv_pep440 yv_small_str)
# set_target_properties(test_pep508_comprehensive PROPERTIES CXX_STANDARD 20 RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/tests)
# add_test(NAME pep508_comprehensive COMMAND test_pep508_comprehensive)

add_executable(test_distribution_types test_distribution_types.cpp)
target_link_libraries(test_distribution_types PRIVATE yv_distribution_types yv_pep440)
set_target_properties(test_distribution_types PROPERTIES CXX_STANDARD 20 RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/tests)
add_test(NAME distribution_types COMMAND test_distribution_types)

add_executable(test_platform_tags test_platform_tags.cpp)
target_link_libraries(test_platform_tags PRIVATE yv_platform_tags)
set_target_properties(test_platform_tags PROPERTIES CXX_STANDARD 20 RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/tests)
add_test(NAME platform_tags COMMAND test_platform_tags)

add_executable(test_settings test_settings.cpp)
target_link_libraries(test_settings PRIVATE yv_settings)
set_target_properties(test_settings PROPERTIES CXX_STANDARD 20 RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/tests)
add_test(NAME settings COMMAND test_settings)

add_executable(test_requirements test_requirements.cpp)
target_link_libraries(test_requirements PRIVATE yv_requirements yv_pep508 yv_normalize)
set_target_properties(test_requirements PROPERTIES CXX_STANDARD 20 RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/tests)
add_test(NAME requirements COMMAND test_requirements)

add_executable(test_client test_client.cpp)
target_link_libraries(test_client PRIVATE yv_client yv_distribution_types)
set_target_properties(test_client PROPERTIES CXX_STANDARD 20 RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/tests)
add_test(NAME client COMMAND test_client)

add_executable(test_installer test_installer.cpp)
target_link_libraries(test_installer PRIVATE yv_installer yv_install_wheel yv_distribution_types yv_pep440 z)
set_target_properties(test_installer PROPERTIES CXX_STANDARD 20 RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/tests)
add_test(NAME installer COMMAND test_installer)

add_executable(test_workspace test_workspace.cpp)
target_link_libraries(test_workspace PRIVATE yv_workspace yv_pep440 yv_pep508)
set_target_properties(test_workspace PROPERTIES CXX_STANDARD 20 RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/tests)
add_test(NAME workspace COMMAND test_workspace)

add_executable(test_python test_python.cpp)
target_link_libraries(test_python PRIVATE yv_python yv_pep440)
set_target_properties(test_python PROPERTIES CXX_STANDARD 20 RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/tests)
add_test(NAME python COMMAND test_python)

add_executable(test_scripts test_scripts.cpp)
target_link_libraries(test_scripts PRIVATE yv_scripts)
set_target_properties(test_scripts PROPERTIES CXX_STANDARD 20 RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/tests)
add_test(NAME scripts COMMAND test_scripts)

add_executable(test_extract test_extract.cpp)
target_link_libraries(test_extract PRIVATE yv_extract)
set_target_properties(test_extract PROPERTIES CXX_STANDARD 20 RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/tests)
add_test(NAME extract COMMAND test_extract)

add_executable(test_normalize test_normalize.cpp)
target_link_libraries(test_normalize PRIVATE yv_normalize)
set_target_properties(test_normalize PROPERTIES CXX_STANDARD 20 RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/tests)
add_test(NAME normalize COMMAND test_normalize)

add_executable(test_git test_git.cpp)
target_link_libraries(test_git PRIVATE yv_git yv_git_types)
set_target_properties(test_git PROPERTIES CXX_STANDARD 20 RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/tests)
add_test(NAME git COMMAND test_git)

add_executable(test_build_util test_build.cpp)
target_link_libraries(test_build_util PRIVATE yv_build)
set_target_properties(test_build_util PROPERTIES CXX_STANDARD 20 RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/tests)
add_test(NAME build_util COMMAND test_build_util)

add_executable(test_virtualenv test_virtualenv.cpp)
target_link_libraries(test_virtualenv PRIVATE yv_virtualenv)
set_target_properties(test_virtualenv PROPERTIES CXX_STANDARD 20 RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/tests)
add_test(NAME virtualenv COMMAND test_virtualenv)

# Resolver tests (disabled: Version type conflict with pep440)
# add_executable(test_resolver test_resolver.cpp)
# target_link_libraries(test_resolver PRIVATE yv_resolver yv_pep440)
# set_target_properties(test_resolver PROPERTIES CXX_STANDARD 20 RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/tests)
# add_test(NAME resolver COMMAND test_resolver)
