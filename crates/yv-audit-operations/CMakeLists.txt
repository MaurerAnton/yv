add_library(yv_audit_operations STATIC
    src/audit_ops.cpp
)
target_include_directories(yv_audit_operations PUBLIC include)
target_link_libraries(yv_audit_operations PUBLIC
    yv_audit
    yv_cache
    yv_command_support
    yv_configuration
    yv_distribution_types
    yv_fs
    yv_installer
    yv_lock
    yv_normalize
    yv_pep440
    yv_pep508
    yv_pypi_types
    yv_redacted
    yv_warnings
)
set_target_properties(yv_audit_operations PROPERTIES CXX_STANDARD 20)
