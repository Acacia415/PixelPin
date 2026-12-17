add_library(swooframe_ui_desktop STATIC
    desktop_action_model.hpp
    desktop_action_model.cpp
    desktop_action_options.cpp
    desktop_popups.hpp
    desktop_popups.cpp
    floating_ball_widget.hpp
    floating_ball_widget.cpp
    fixed_toolbar_widget.hpp
    fixed_toolbar_widget.cpp
    desktop_entry_controller.cpp
    desktop_entry_menu.cpp
    desktop_entry_state.cpp
    desktop_native_environment.cpp
)

set_target_properties(swooframe_ui_desktop PROPERTIES
    AUTOMOC ON
    AUTORCC ON
    AUTOUIC ON
)

target_include_directories(swooframe_ui_desktop PUBLIC
    "${CMAKE_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}"
)

target_link_libraries(swooframe_ui_desktop PUBLIC
    swooframe_ui_foundation
    swooframe_contracts
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
)

if(WIN32)
    target_link_libraries(swooframe_ui_desktop PRIVATE user32 dwmapi)
endif()
