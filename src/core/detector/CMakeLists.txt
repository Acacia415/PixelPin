add_library(swooframe_core_detector STATIC
    element_hit_stack.cpp
    win32_window_cache.cpp
    uia_tree_prober.cpp
)
target_link_libraries(swooframe_core_detector PUBLIC swooframe_contracts)
if(WIN32)
    target_compile_definitions(swooframe_core_detector PRIVATE WINVER=0x0A00 _WIN32_WINNT=0x0A00)
    target_link_libraries(swooframe_core_detector PRIVATE user32 dwmapi ole32 oleaut32)
endif()
