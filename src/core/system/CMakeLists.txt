find_package(Qt6 REQUIRED COMPONENTS Sql)

add_library(pixelpin_core_system STATIC
    hkcu_integration.cpp
    pin_archive_store.cpp
    pin_archive_format.cpp
    pending_system_providers.cpp
)
target_link_libraries(pixelpin_core_system PUBLIC pixelpin_contracts
    PRIVATE pixelpin_core_config pixelpin_core_capture pixelpin_fakes Qt6::Core Qt6::Sql)
if(WIN32)
    target_link_libraries(pixelpin_core_system PRIVATE advapi32 shell32)
endif()
