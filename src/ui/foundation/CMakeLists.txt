add_library(swooframe_ui_foundation STATIC
    theme_manager.hpp
    theme_manager.cpp
    ui_theme_tokens.hpp
    ui_theme_tokens.cpp
    ui_accessibility_theme.cpp
    dwm_glass_helper.hpp
    dwm_glass_helper.cpp
    glass_caption_bar.hpp
    glass_caption_bar.cpp
    glass_surface_painter.cpp
    watermark.cpp
    watermark_text_dialog.cpp
    builtin_key_router.cpp
    ocr_application_language.cpp
    ocr_window_preferences.cpp
    ocr_worker.cpp
    native_save_dialog.cpp
    capture_window_geometry.cpp
    screenshot_sound.cpp
    settings_check_box.cpp
    color_picker_controls.hpp
    color_picker_controls.cpp
    modern_color_picker.hpp
    modern_color_picker.cpp
    foundation_icons.qrc
)

set_target_properties(swooframe_ui_foundation PROPERTIES
    AUTOMOC ON
    AUTORCC ON
    AUTOUIC ON
)

target_include_directories(swooframe_ui_foundation PUBLIC
    "${CMAKE_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}"
)

target_link_libraries(swooframe_ui_foundation PUBLIC
    swooframe_contracts
    swooframe_ocr_text
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::Svg
)

if(WIN32)
    target_link_libraries(swooframe_ui_foundation PRIVATE advapi32 dwmapi user32 ole32 shell32 uuid comdlg32 winmm runtimeobject)
endif()
