add_library(swooframe_ui_overlay STATIC
    overlay_frame_painter.hpp
    overlay_frame_painter.cpp
    selection_rect_controller.hpp
    selection_rect_controller.cpp
    magnifier_hud.hpp
    magnifier_hud.cpp
    selection_info_bar.hpp
    selection_info_bar.cpp
    selection_coordinate_dialog.cpp
    capture_presets.cpp
    selection_preset_actions.cpp
    selection_preset_dialogs.cpp
    overlay_save_dialog.hpp
    overlay_save_dialog.cpp
    overlay_save_layout.cpp
    overlay_save_jobs.cpp
    overlay_save_paths.cpp
    overlay_save_success.cpp
    save_export_job.cpp
    save_image_preview.cpp
    save_pdf_export.cpp
    overlay_translate_layer.hpp
    overlay_translate_layer.cpp
    translate_screenshot.cpp
    overlay_canvas_bridge.hpp
    overlay_canvas_bridge.cpp
    overlay_canvas_render.cpp
    overlay_vector_preview.cpp
    overlay_backdrop_effects.cpp
    overlay_annotation_tools.cpp
    annotation_pencil.cpp
    annotation_arrow.cpp
    annotation_geometry.cpp
    annotation_eraser_rectangle.cpp
    annotation_draft.cpp
    annotation_text_editor.cpp
    annotation_session_preferences.cpp
    overlay_mosaic_preview.cpp
    overlay_watermark.cpp
    auto_mosaic_candidates.cpp
    auto_mosaic_layer.cpp
    overlay_screen_widget.hpp
    overlay_screen_widget.cpp
    overlay_screen_input.cpp
    capture_shortcut_tips.cpp
    capture_keyboard_frame.cpp
    capture_session.hpp
    capture_session.cpp
    capture_hover_selection.cpp
    capture_close_confirmation.cpp
    capture_polygon.cpp
    capture_history.cpp
    capture_qr_layer.cpp
    capture_toolbar_controller.cpp
    overlay_shortcut_router.cpp
)

set_target_properties(swooframe_ui_overlay PROPERTIES
    AUTOMOC ON
    AUTORCC ON
    AUTOUIC ON
)

target_include_directories(swooframe_ui_overlay PUBLIC
    "${CMAKE_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}"
)

target_link_libraries(swooframe_ui_overlay PUBLIC
    swooframe_save_templates
    swooframe_ui_toolbar
    swooframe_ui_foundation
    swooframe_contracts
    swooframe_fakes
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
)
