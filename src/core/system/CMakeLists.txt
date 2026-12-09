add_library(pixelpin_core_system STATIC
    hkcu_integration.cpp
    pending_system_providers.cpp
)
target_link_libraries(pixelpin_core_system PUBLIC pixelpin_contracts
    PRIVATE pixelpin_core_config pixelpin_fakes Qt6::Core)
if(WIN32)
    target_link_libraries(pixelpin_core_system PRIVATE advapi32 shell32)
endif()
