add_library(pixelpin_app_shell STATIC
    service_registry.hpp
    service_registry.cpp
    single_instance_ipc.hpp
    single_instance_ipc.cpp
    app_controller.hpp
    app_controller.cpp
    app_tray_menu.cpp
    app_system_preferences.cpp
    release_updates.hpp
    release_updates.cpp
    release_update_preferences.cpp
    app_release_updates.cpp
    local_crash_diagnostics.hpp
    local_crash_diagnostics.cpp
    app_capture_and_pin.cpp
    autocad_capture_focus.cpp
    app_input_compatibility.cpp
    app_clipboard_images.cpp
    app_focused_paste.cpp
    app_save_workflows.cpp
    app_auto_save_ledger.cpp
    app_history_preferences.cpp
    app_custom_actions.cpp
    app_hotkeys.cpp
    app_workflow_router.cpp
    app_recognition_windows.cpp
    app_translated_pin.cpp
    "${CMAKE_SOURCE_DIR}/assets/assets.qrc"
    "${CMAKE_SOURCE_DIR}/config/config.qrc"
)

set_target_properties(pixelpin_app_shell PROPERTIES
    AUTOMOC ON
    AUTORCC ON
    AUTOUIC ON
)

target_include_directories(pixelpin_app_shell PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")

target_link_libraries(pixelpin_app_shell PUBLIC
    pixelpin_contracts
    pixelpin_fakes
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::Network
    Qt6::Svg
    Qt6::PrintSupport
)

# Automatic Real-vs-Fake core provider binding (PIXELPIN_USE_FAKE_CORE = AUTO | ON | OFF)
set(_pixelpin_core_modules
    config capture detector input annotations ocr translate longshot recorder aitoolbox system)

foreach(_mod IN LISTS _pixelpin_core_modules)
    string(TOUPPER "${_mod}" _mod_upper)
    set(_target "pixelpin_core_${_mod}")
    if(PIXELPIN_USE_FAKE_CORE STREQUAL "ON")
        # Force deterministic header-only fakes even if core targets exist
    elseif(TARGET ${_target})
        target_link_libraries(pixelpin_app_shell PUBLIC ${_target})
        target_compile_definitions(pixelpin_app_shell PUBLIC "PIXELPIN_HAS_CORE_${_mod_upper}=1")
    elseif(PIXELPIN_USE_FAKE_CORE STREQUAL "OFF")
        message(FATAL_ERROR "PIXELPIN_USE_FAKE_CORE=OFF requires target ${_target}, which is missing.")
    endif()
endforeach()

# Automatic Track B UI library binding when merged
set(_pixelpin_ui_modules
    foundation theme_glass toolbar canvas overlay pin desktop workflows dialogs settings)
foreach(_umod IN LISTS _pixelpin_ui_modules)
    string(TOUPPER "${_umod}" _umod_upper)
    set(_utarget "pixelpin_ui_${_umod}")
    if(TARGET ${_utarget})
        target_link_libraries(pixelpin_app_shell PUBLIC ${_utarget})
        target_compile_definitions(pixelpin_app_shell PUBLIC "PIXELPIN_HAS_UI_${_umod_upper}=1")
    endif()
endforeach()

if(WIN32)
    target_link_libraries(pixelpin_app_shell PRIVATE ole32 oleaut32 uuid)
endif()

set(_app_sources main.cpp)
if(WIN32)
    list(APPEND _app_sources pixelpin.rc)
endif()

add_executable(PixelPin WIN32 ${_app_sources})
target_include_directories(PixelPin PRIVATE "${CMAKE_SOURCE_DIR}/assets/icons")
target_link_libraries(PixelPin PRIVATE pixelpin_app_shell)
