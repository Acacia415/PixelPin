add_library(swooframe_core_config STATIC
    storage_policy.cpp
    legacy_migration.cpp
    settings_schema.cpp
    settings_validation.cpp
    settings_shortcuts.cpp
    save_template_validation.cpp
    settings_json_io.cpp
    pixconf_transfer.cpp
)
target_link_libraries(swooframe_core_config PUBLIC swooframe_contracts PRIVATE Qt6::Gui swooframe_save_templates)
