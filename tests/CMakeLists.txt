# Модульные и интеграционные тесты YV

function(yv_add_test test_name source_file)
    add_executable(test_${test_name} ${source_file})
    target_link_libraries(test_${test_name} PRIVATE ${ARGN})
    set_target_properties(test_${test_name} PROPERTIES
        CXX_STANDARD 20
        CXX_STANDARD_REQUIRED ON
        RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/tests
    )
    add_test(NAME ${test_name} COMMAND test_${test_name})
endfunction()

# Базовые крейты ОС, ФС, потоков, оболочек и конфигурации
yv_add_test(core_foundation test_core_foundation.cpp
    yv_console yv_dirs yv_errors yv_fs yv_globfilter yv_logging yv_macros
    yv_performance_memory_allocator yv_preview yv_shell yv_state yv_static
    yv_threads yv_unix yv_version yv_warnings yv_windows
)

# PEP 440, нормализация имён и PEP 508
yv_add_test(pep440 test_pep440.cpp yv_pep440)
yv_add_test(pep440_comprehensive test_pep440_comprehensive.cpp yv_pep440)
yv_add_test(pep440_ranges test_pep440_ranges.cpp yv_pep440)
yv_add_test(normalize test_normalize.cpp yv_normalize)
yv_add_test(pep508 test_pep508.cpp yv_pep508 yv_pep440 yv_small_str)
yv_add_test(pep508_comprehensive test_pep508_comprehensive.cpp yv_pep508 yv_pep440 yv_small_str)
yv_add_test(pep508_markers test_pep508_markers.cpp yv_pep508 yv_normalize)

# Платформы, теги и имена дистрибутивов
yv_add_test(platform_tags test_platform_tags.cpp yv_platform_tags yv_platform)
yv_add_test(distribution_filename test_distribution_filename.cpp yv_distribution_filename yv_platform yv_platform_tags)

# URL, авторизация, Sigstore, ключи кеша, Git, трамплины, распаковка и кеш
yv_add_test(auth_and_url test_auth_and_url.cpp
    yv_auth yv_git_types yv_keyring yv_netrc yv_redacted yv_sigstore OpenSSL::Crypto
)
yv_add_test(cache_key_info test_cache_key_info.cpp yv_cache_info yv_cache_key yv_redacted)
yv_add_test(git test_git.cpp yv_git yv_git_types yv_fs yv_unix)
yv_add_test(trampoline test_trampoline.cpp yv_trampoline yv_trampoline_builder yv_fs)
yv_add_test(extract test_extract.cpp yv_extract yv_fs ZLIB::ZLIB)
yv_add_test(cache test_cache.cpp yv_cache)

# Типы PyPI, дистрибутивы, конфигурация, настройки и HTTP-клиент
yv_add_test(pypi_types test_pypi_types.cpp yv_pypi_types nlohmann_json::nlohmann_json)
yv_add_test(distribution_types test_distribution_types.cpp yv_distribution_types yv_metadata yv_pep440 yv_pypi_types)
yv_add_test(configuration test_configuration.cpp yv_configuration yv_torch)
yv_add_test(settings test_settings.cpp yv_settings)
yv_add_test(client test_client.cpp yv_client yv_cache yv_test httplib::httplib Threads::Threads)

# Установка wheel, сборка пакетов, virtualenv, bin-install и экосистема Python
yv_add_test(install_wheel test_install_wheel.cpp yv_install_wheel yv_test)
yv_add_test(build_util test_build.cpp yv_build)
yv_add_test(build_backend test_build_backend.cpp yv_build_backend yv_distribution_filename yv_extract)
yv_add_test(distribution_and_build_frontend test_distribution_and_build_frontend.cpp
    yv_distribution yv_build_frontend yv_client yv_extract yv_test
)
yv_add_test(virtualenv test_virtualenv.cpp yv_virtualenv yv_fs yv_unix)
yv_add_test(bin_install test_bin_install.cpp yv_bin_install yv_extract yv_fs)
yv_add_test(python_types test_python_types.cpp yv_python_types)
yv_add_test(python_discovery test_python_discovery.cpp
    yv_python_discovery yv_python_interpreter yv_python_managed yv_python_types
)
yv_add_test(python test_python.cpp yv_python yv_pep440)

# Скрипты, редактирование проектов, workspace, требования, резолвер, lockfile, инсталлятор
yv_add_test(scripts test_scripts.cpp yv_scripts)
yv_add_test(project_edit test_project_edit.cpp yv_project_edit toml11::toml11)
yv_add_test(workspace test_workspace.cpp yv_workspace yv_pep440 yv_pep508)
yv_add_test(requirements test_requirements.cpp yv_requirements yv_requirements_txt yv_pep508 yv_normalize)
yv_add_test(resolver test_resolver.cpp yv_resolver yv_pep440)
yv_add_test(lock test_lock.cpp yv_lock nlohmann_json::nlohmann_json toml11::toml11)
yv_add_test(installer test_installer.cpp yv_installer yv_install_wheel yv_types yv_test ZLIB::ZLIB)
yv_add_test(command_support test_command_support.cpp yv_command_support)

# Инструменты, аудит, публикация, тестовая оснастка и парсер CLI
yv_add_test(tool test_tool.cpp yv_tool)
yv_add_test(audit test_audit.cpp yv_audit httplib::httplib nlohmann_json::nlohmann_json Threads::Threads)
yv_add_test(publish test_publish.cpp yv_publish yv_test)
yv_add_test(harness test_harness.cpp yv_test yv_extract httplib::httplib nlohmann_json::nlohmann_json Threads::Threads)
yv_add_test(cli test_cli.cpp yv_cli)

# Операционный слой высокого уровня (Wave 5B)
yv_add_test(ops_resolve_install test_ops_resolve_install.cpp
    yv_dispatch yv_resolve_operations yv_install_operations yv_test
)
yv_add_test(ops_lock_audit test_ops_lock_audit.cpp
    yv_lock_operations yv_audit_operations yv_test httplib::httplib Threads::Threads
)
yv_add_test(ops_environment test_ops_environment.cpp
    yv_environment_operations yv_lock_operations yv_unix yv_test
)

# Командные крейты верхнего уровня (Wave 6B)
yv_add_test(commands_integration test_commands_integration.cpp
    yv_project_commands yv_pip_commands yv_build_commands yv_publish_commands
    yv_workspace_commands yv_python_commands yv_tool_commands
    yv_virtualenv yv_test nlohmann_json::nlohmann_json
)
