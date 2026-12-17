add_library(swooframe_ui_settings STATIC
    settings_dialog_shell.hpp
    settings_dialog_shell.cpp
    settings_frame.cpp
    settings_desktop_options.cpp
    settings_widgets.cpp
    suffix_line_edit.hpp
    suffix_line_edit.cpp
    settings_selectors.cpp
    settings_editors.cpp
    settings_ocr_languages.cpp
    settings_watermark.cpp
    settings_custom_shortcuts.cpp
    settings_hotkeys.cpp
    settings_ignored_processes.cpp
    settings_shortcut_exclusions.cpp
    settings_mouse_actions.cpp
    settings_builtin_shortcuts.cpp
    settings_proxy.cpp
    release_update_progress_dialog.hpp
    release_update_progress_dialog.cpp
    release_notice.cpp
    page_general_and_capture.cpp
    page_pin_and_mark.cpp
    page_toolbar_and_shortcuts.cpp
    page_ocr_and_translate.cpp
    page_longshot_and_record.cpp
    page_system_proxy_update.cpp
)

set_target_properties(swooframe_ui_settings PROPERTIES
    AUTOMOC ON
    AUTORCC ON
    AUTOUIC ON
)

target_compile_definitions(swooframe_ui_settings PRIVATE SWOOFRAME_BUILD_VERSION="${PROJECT_VERSION}")

target_include_directories(swooframe_ui_settings PUBLIC
    "${CMAKE_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}"
)

target_link_libraries(swooframe_ui_settings PUBLIC
    swooframe_ui_workflows
    swooframe_ui_pin
    swooframe_ui_overlay
    swooframe_ui_toolbar
    swooframe_ui_foundation
    swooframe_contracts
    swooframe_fakes
    Qt6::Core
    Qt6::Gui
    Qt6::Network
    Qt6::Widgets
    PRIVATE swooframe_ui_desktop
)
