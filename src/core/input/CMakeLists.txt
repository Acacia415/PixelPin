add_library(swooframe_core_input STATIC
    hotkey_manager.cpp
    win_drag_hook.cpp
)
target_link_libraries(swooframe_core_input PUBLIC swooframe_contracts PRIVATE Qt6::Core)
if(WIN32)
    target_link_libraries(swooframe_core_input PRIVATE user32 shell32)
endif()
