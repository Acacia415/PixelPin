add_library(swooframe_ui_toolbar STATIC
    vector_icon_atlas.hpp
    vector_icon_atlas.cpp
    toolbar_fluent_style.hpp
    toolbar_fluent_style.cpp
    annotation_subbar.hpp
    annotation_subbar.cpp
    annotation_option_buttons.cpp
    annotation_mosaic_controls.cpp
    annotation_eraser_controls.cpp
    annotation_spotlight_controls.cpp
    annotation_watermark_controls.cpp
    toolbar_item_widgets.hpp
    toolbar_item_widgets.cpp
    capture_main_toolbar.hpp
    capture_main_toolbar.cpp
    capture_mark_toolbar.cpp
    annotation_tool_icons.cpp
    mark_toolbar_options.hpp
    mark_toolbar_options.cpp
    toolbar_customizer_dialog.hpp
    customizer_action_row.cpp
    toolbar_customizer_dialog.cpp
)

set_target_properties(swooframe_ui_toolbar PROPERTIES
    AUTOMOC ON
    AUTORCC ON
    AUTOUIC ON
)

target_include_directories(swooframe_ui_toolbar PUBLIC
    "${CMAKE_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}"
)

target_link_libraries(swooframe_ui_toolbar PUBLIC
    swooframe_ui_foundation
    swooframe_contracts
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
)
