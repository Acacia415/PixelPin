add_library(pixelpin_core_input STATIC
    hotkey_manager.cpp
    win_drag_hook.cpp
)
target_link_libraries(pixelpin_core_input PUBLIC pixelpin_contracts PRIVATE Qt6::Core)
if(WIN32)
    target_link_libraries(pixelpin_core_input PRIVATE user32 shell32)
endif()
