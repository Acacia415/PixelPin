add_library(pixelpin_ui_overlay STATIC
    overlay_frame_painter.hpp
    overlay_frame_painter.cpp
    selection_rect_controller.hpp
    selection_rect_controller.cpp
    magnifier_hud.hpp
    magnifier_hud.cpp
    selection_info_bar.hpp
    selection_info_bar.cpp
    overlay_screen_widget.hpp
    overlay_screen_widget.cpp
    capture_session.hpp
    capture_session.cpp
    overlay_shortcut_router.cpp
)

set_target_properties(pixelpin_ui_overlay PROPERTIES
    AUTOMOC ON
    AUTORCC ON
    AUTOUIC ON
)

target_include_directories(pixelpin_ui_overlay PUBLIC
    "${CMAKE_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}"
)

target_link_libraries(pixelpin_ui_overlay PUBLIC
    pixelpin_ui_foundation
    pixelpin_contracts
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
)
