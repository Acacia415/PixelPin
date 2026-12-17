add_library(swooframe_ui_workflows STATIC
    ocr_split_window.hpp
    ocr_image_pane.cpp
    ocr_split_window.cpp
    ocr_window_options.cpp
    ocr_copy_confirmation.cpp
    ocr_recognition.cpp
    history_center_dialog.hpp
    history_center_dialog.cpp
    history_pin_groups.cpp
    history_screenshots.cpp
    history_thumbnails.cpp
    workflow_hud_controls.hpp
    workflow_hud_controls.cpp
    longshot_preview_hud.hpp
    longshot_preview_hud.cpp
    longshot_hud_layout.cpp
    longshot_preview_widgets.cpp
    longshot_frame_worker.cpp
    image_edit_window.hpp
    image_edit_canvas.cpp
    image_edit_operations.cpp
    image_edit_window.cpp
    image_edit_layout.cpp
    image_edit_controls.cpp
    image_print.cpp
    recorder_hud_window.hpp
    recorder_hud_window.cpp
    recorder_hud_layout.cpp
    recorder_device_menu.cpp
    recorder_output.cpp
    recorder_preview_windows.hpp
    recorder_region_overlay.cpp
    recorder_camera_overlay.cpp
    table_markdown_dialog.hpp
    table_markdown_dialog.cpp
    ai_recognition_jobs.cpp
    ai_recognition_layout.cpp
    translation_worker.cpp
    translation_window.hpp
    translation_window.cpp
)

set_target_properties(swooframe_ui_workflows PROPERTIES
    AUTOMOC ON
    AUTORCC ON
    AUTOUIC ON
)

target_include_directories(swooframe_ui_workflows PUBLIC
    "${CMAKE_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}"
)

target_link_libraries(swooframe_ui_workflows PUBLIC
    swooframe_ui_pin
    swooframe_ui_overlay
    swooframe_ui_toolbar
    swooframe_ui_foundation
    swooframe_formula
    swooframe_contracts
    swooframe_fakes
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::Svg
    Qt6::PrintSupport
)
