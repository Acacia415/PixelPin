add_library(swooframe_ui_pin STATIC
    pin_viewport_transform.hpp
    pin_viewport_transform.cpp
    pin_penetration_bar.cpp
    pin_ocr_text_layer.hpp
    pin_ocr_text_layer.cpp
    pin_ocr_text_mapping.cpp
    pin_thumbnail_collapse.hpp
    pin_thumbnail_collapse.cpp
    pin_markup_bridge.hpp
    pin_markup_bridge.cpp
    pin_live_window_mirror.hpp
    pin_live_window_mirror.cpp
    pin_native_window_source.cpp
    pin_window.hpp
    pin_window.cpp
    pin_window_archive.cpp
    pin_context_menu.cpp
    pin_shortcut_source.cpp
    pin_input_router.cpp
    pin_mouse_actions.cpp
    pin_frame_resize.cpp
    pin_placement.cpp
    pin_paint.cpp
    pin_shadow.cpp
    pin_title_bar.hpp
    pin_title_bar.cpp
    pin_window_chrome.cpp
    pin_content_drag.cpp
    pin_mime_data.cpp
    pin_mime_cards.cpp
    pin_multi_selection.cpp
    pin_close_confirmation.cpp
    pin_lock_tip.cpp
    pin_drag_shake.cpp
)

set_target_properties(swooframe_ui_pin PROPERTIES
    AUTOMOC ON
    AUTORCC ON
    AUTOUIC ON
)

if(WIN32)
    target_link_libraries(swooframe_ui_pin PRIVATE dwmapi user32 gdi32 ole32)
endif()

target_include_directories(swooframe_ui_pin PUBLIC
    "${CMAKE_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}"
)

target_link_libraries(swooframe_ui_pin PUBLIC
    swooframe_ui_overlay
    swooframe_ui_toolbar
    swooframe_ui_foundation
    swooframe_contracts
    swooframe_fakes
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
)
