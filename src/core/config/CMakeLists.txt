add_library(pixelpin_core_config STATIC
    storage_policy.cpp
    settings_schema.cpp
    settings_validation.cpp
    settings_shortcuts.cpp
    save_template_validation.cpp
    settings_json_io.cpp
    pixconf_transfer.cpp
)
target_link_libraries(pixelpin_core_config PUBLIC pixelpin_contracts PRIVATE Qt6::Gui pixelpin_save_templates)
